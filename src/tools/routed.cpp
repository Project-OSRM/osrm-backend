#include "server/header_size.hpp"
#include "server/server.hpp"
#include "util/exception_utils.hpp"
#include "util/log.hpp"
#include "util/meminfo.hpp"
#include "util/version.hpp"

#include "osrm/datasets.hpp"
#include "osrm/engine_config.hpp"
#include "osrm/exception.hpp"
#include "osrm/osrm.hpp"
#include "osrm/storage_config.hpp"

#include "util/program_options_path.hpp"
#include <boost/algorithm/string/case_conv.hpp>
#include <boost/any.hpp>
#include <boost/program_options.hpp>

#include <cstdlib>

#include <signal.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <iostream>
#include <mutex>
#include <new>
#include <string>
#include <thread>

#ifdef _WIN32
// The console control handler runs on a thread of its own. It asks the main thread to shut down
// the server, like a signal does on other platforms.
std::promise<void> stop_requested;
std::once_flag stop_requested_once;
std::chrono::seconds console_shutdown_timeout{2};

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    switch (ctrl_type)
    {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
        std::call_once(stop_requested_once, [] { stop_requested.set_value(); });
        return TRUE;
    case CTRL_CLOSE_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        // Windows terminates the process as soon as the handler returns for these events, so
        // don't return while the main thread shuts down. Its exit, after the shutdown completed
        // or with the hard abort, also ends this thread. The bound only matters if the main
        // thread hangs; Windows also ends the process once its own limit for the event passes.
        std::call_once(stop_requested_once, [] { stop_requested.set_value(); });
        std::this_thread::sleep_for(console_shutdown_timeout + std::chrono::seconds(5));
        return TRUE;
    default:
        return FALSE;
    }
}
#endif

using namespace osrm;

const static unsigned INIT_OK_START_ENGINE = 0;
const static unsigned INIT_OK_DO_NOT_START_ENGINE = 1;
const static unsigned INIT_FAILED = -1;

namespace osrm::engine
{
std::istream &operator>>(std::istream &in, EngineConfig::Algorithm &algorithm)
{
    std::string token;
    in >> token;
    boost::to_lower(token);

    if (token == "ch")
        algorithm = EngineConfig::Algorithm::CH;
    else if (token == "mld")
        algorithm = EngineConfig::Algorithm::MLD;
    else
        throw util::RuntimeError(token, ErrorCode::UnknownAlgorithm, SOURCE_REF);
    return in;
}

} // namespace osrm::engine

// overload validate for the double type to allow "unlimited" as an input
namespace boost
{
void validate(boost::any &v, const std::vector<std::string> &values, double *, double)
{
    boost::program_options::validators::check_first_occurrence(v);
    const std::string &s = boost::program_options::validators::get_single_string(values);

    if (s == "unlimited")
    {
        v = -1.0;
    }
    else
    {
        try
        {
            v = std::stod(s);
        }
        catch (const std::invalid_argument &)
        {
            throw boost::program_options::validation_error(
                boost::program_options::validation_error::invalid_option_value);
        }
    }
}
} // namespace boost

// generate boost::program_options object for the routing part
inline unsigned generateServerProgramOptions(const int argc,
                                             const char *argv[],
                                             std::filesystem::path &base_path,
                                             std::string &ip_address,
                                             int &ip_port,
                                             bool &trial,
                                             EngineConfig &config,
                                             int &requested_thread_num,
                                             short &keepalive_timeout,
                                             int &shutdown_timeout,
                                             unsigned &max_header_size,
                                             std::uint64_t &max_body_size)
{
    using boost::program_options::value;
    using std::filesystem::path;

    const auto hardware_threads = std::max<int>(1, std::thread::hardware_concurrency());

    // declare a group of options that will be allowed only on command line
    boost::program_options::options_description generic_options("Options");
    generic_options.add_options()                                           //
        ("version,v", "Show version")                                       //
        ("help,h", "Show this help message")                                //
        ("list-inputs", "List required and optional input file extensions") //
        ("verbosity,l",
#ifdef NDEBUG
         boost::program_options::value<std::string>(&config.verbosity)->default_value("INFO"),
#else
         boost::program_options::value<std::string>(&config.verbosity)->default_value("DEBUG"),
#endif
         std::string("Log verbosity level: " + util::LogPolicy::GetLevels()).c_str()) //
        ("trial", value<bool>(&trial)->implicit_value(true), "Quit after initialization");

    // declare a group of options that will be allowed on command line
    boost::program_options::options_description config_options("Configuration");
    config_options.add_options() //
        ("ip,i",
         value<std::string>(&ip_address)->default_value("0.0.0.0"),
         "IP address") //
        ("port,p",
         value<int>(&ip_port)->default_value(5000),
         "TCP/IP port") //
        ("threads,t",
         value<int>(&requested_thread_num)->default_value(hardware_threads),
         "Number of threads to use") //
        ("keepalive-timeout,k",
         value<short>(&keepalive_timeout)->default_value(5),
         "Default keepalive-timeout. Default: 5 seconds.") //
        ("shutdown-timeout",
         value<int>(&shutdown_timeout)->default_value(2),
         "Seconds to wait for open requests to finish after SIGINT, SIGQUIT or SIGTERM before "
         "aborting. Default: 2 seconds.") //
        ("shared-memory,s",
         value<bool>(&config.use_shared_memory)->implicit_value(true)->default_value(false),
         "Load data from shared memory") //
        ("memory_file",
         value<std::filesystem::path>(&config.memory_file),
         "DEPRECATED: Will behave the same as --mmap.")(
            "mmap,m",
            value<bool>(&config.use_mmap)->implicit_value(true)->default_value(false),
            "Map datafiles directly, do not use any additional memory.") //
        ("dataset-name",
         value<std::string>(&config.dataset_name),
         "Name of the shared memory dataset to connect to.") //
        ("algorithm,a",
         value<EngineConfig::Algorithm>(&config.algorithm)
             ->default_value(EngineConfig::Algorithm::CH, "CH"),
         "Algorithm to use for the data. Can be CH, MLD.") //
        ("disable-feature-dataset",
         value<std::vector<storage::FeatureDataset>>(&config.disable_feature_dataset)->multitoken(),
         "Disables a feature dataset from being loaded into memory if not needed. Options: "
         "ROUTE_STEPS, ROUTE_GEOMETRY") //
        ("max-isochrone-search-nodes",
         value<int>(&config.max_isochrone_search_nodes)
             ->default_value(config.max_isochrone_search_nodes),
         "Max. discovered network nodes per isochrone search (positive)") //
        ("max-isochrone-grid-cells",
         value<int>(&config.max_isochrone_grid_cells)
             ->default_value(config.max_isochrone_grid_cells),
         "Max. grid cells per isochrone request (positive)") //
        ("max-isochrone-output-coordinates",
         value<int>(&config.max_isochrone_output_coordinates)
             ->default_value(config.max_isochrone_output_coordinates),
         "Max. output coordinates across all contours (positive)") //
        ("max-viaroute-size",
         value<int>(&config.max_locations_viaroute)->default_value(500),
         "Max. locations supported in viaroute query") //
        ("max-trip-size",
         value<int>(&config.max_locations_trip)->default_value(100),
         "Max. locations supported in trip query") //
        ("max-table-size",
         value<int>(&config.max_locations_distance_table)->default_value(100),
         "Max. locations supported in distance table query") //
        ("max-matching-size",
         value<int>(&config.max_locations_map_matching)->default_value(100),
         "Max. locations supported in map matching query") //
        ("max-nearest-size",
         value<int>(&config.max_results_nearest)->default_value(100),
         "Max. results supported in nearest query") //
        ("max-nearest-locations",
         value<int>(&config.max_locations_nearest)->default_value(10),
         "Max. locations supported in nearest query") //
        ("max-alternatives",
         value<int>(&config.max_alternatives)->default_value(3),
         "Max. number of alternatives supported in the MLD route query") //
        ("max-matching-radius",
         value<double>(&config.max_radius_map_matching)->default_value(-1.0),
         "Max. radius size supported in map matching query. Default: unlimited.") //
        ("default-radius",
         value<double>(&config.default_radius)->default_value(-1.0),
         "Default radius size for queries. Default: unlimited.")(
            "max-header-size",
            value<unsigned>(&max_header_size)->default_value(0),
            "Maximum size of the HTTP headers (including GET request line). Default: auto (based "
            "on maximum coordinates).")(
            "max-request-body-size",
            value<std::uint64_t>(&max_body_size)->default_value(0),
            "Maximum size in bytes of the HTTP request body (JSON POST requests). Default: auto "
            "(based on maximum coordinates).");

    // hidden options, will be allowed on command line, but will not be shown to the user
    boost::program_options::options_description hidden_options("Hidden options");
    hidden_options.add_options()(
        "base,b", value<std::filesystem::path>(&base_path), "base path to .osrm file");

    // positional option
    boost::program_options::positional_options_description positional_options;
    positional_options.add("base", 1);

    // combine above options for parsing
    boost::program_options::options_description cmdline_options;
    cmdline_options.add(generic_options).add(config_options).add(hidden_options);

    const auto *executable = argv[0];
    boost::program_options::options_description visible_options(
        std::filesystem::path(executable).filename().string() + " <base.osrm> [<options>]");
    visible_options.add(generic_options).add(config_options);

    // parse command line options
    boost::program_options::variables_map option_variables;
    try
    {
        boost::program_options::store(boost::program_options::command_line_parser(argc, argv)
                                          .options(cmdline_options)
                                          .positional(positional_options)
                                          .run(),
                                      option_variables);
    }
    catch (const boost::program_options::error &e)
    {
        util::Log(logERROR) << e.what();
        return INIT_FAILED;
    }

    if (option_variables.contains("version"))
    {
        std::cout << OSRM_VERSION << std::endl;
        return INIT_OK_DO_NOT_START_ENGINE;
    }

    if (option_variables.contains("help"))
    {
        std::cout << visible_options;
        return INIT_OK_DO_NOT_START_ENGINE;
    }

    if (option_variables.contains("list-inputs"))
    {
        storage::StorageConfig storage_config;
        storage_config.ListInputFiles(std::cout);
        return INIT_OK_DO_NOT_START_ENGINE;
    }

    boost::program_options::notify(option_variables);

    if (requested_thread_num <= 0)
    {
        // Without a worker, accepted connections would never be read or time out.
        util::Log(logERROR) << "--threads must be at least 1";
        return INIT_FAILED;
    }

    if (shutdown_timeout <= 0)
    {
        util::Log(logERROR) << "--shutdown-timeout must be a positive number of seconds";
        return INIT_FAILED;
    }

    if (max_header_size == 0)
    {
        max_header_size = server::deriveMaxHeaderSize(config);
    }

    if (max_body_size == 0)
    {
        max_body_size = server::deriveMaxBodySize(config);
    }

    if (!config.use_shared_memory && option_variables.contains("base"))
    {
        return INIT_OK_START_ENGINE;
    }
    else if (config.use_shared_memory && !option_variables.contains("base"))
    {
        return INIT_OK_START_ENGINE;
    }
    else if (config.use_shared_memory && option_variables.contains("base"))
    {
        util::Log(logWARNING) << "Shared memory settings conflict with path settings.";
    }

    // Adjust number of threads to hardware concurrency
    requested_thread_num = std::min(hardware_threads, requested_thread_num);

    std::cout << visible_options;
    return INIT_OK_DO_NOT_START_ENGINE;
}

int main(int argc, const char *argv[])
try
{
    util::LogPolicy::GetInstance().Unmute();

    bool trial_run = false;
    std::string ip_address;
    int ip_port;

    EngineConfig config;
    std::filesystem::path base_path;

    int requested_thread_num = 1;
    short keepalive_timeout = 5;
    int shutdown_timeout = 2;
    // Size of 0 means: Determine automatically based on coordinate limits.
    unsigned max_header_size = 0;
    std::uint64_t max_body_size = 0;
    const unsigned init_result = generateServerProgramOptions(argc,
                                                              argv,
                                                              base_path,
                                                              ip_address,
                                                              ip_port,
                                                              trial_run,
                                                              config,
                                                              requested_thread_num,
                                                              keepalive_timeout,
                                                              shutdown_timeout,
                                                              max_header_size,
                                                              max_body_size);
    if (init_result == INIT_OK_DO_NOT_START_ENGINE)
    {
        return EXIT_SUCCESS;
    }
    if (init_result == INIT_FAILED)
    {
        return EXIT_FAILURE;
    }

    util::LogPolicy::GetInstance().SetLevel(config.verbosity);

    if (!base_path.empty())
    {
        config.storage_config = storage::StorageConfig(base_path, config.disable_feature_dataset);
    }
    if (!config.use_shared_memory && !config.storage_config.IsValid())
    {
        util::Log(logERROR) << "Required files are missing, cannot continue";
        return EXIT_FAILURE;
    }
    if (!config.IsValid())
    {
        if (base_path.empty() != config.use_shared_memory)
        {
            util::Log(logWARNING) << "Path settings and shared memory conflicts.";
        }
        return EXIT_FAILURE;
    }

    util::Log() << "starting up engines, " << OSRM_VERSION;

    if (config.use_shared_memory)
    {
        util::Log() << "Loading from shared memory";
    }

    util::Log() << "Threads: " << requested_thread_num;
    util::Log() << "IP address: " << ip_address;
    util::Log() << "IP port: " << ip_port;
    util::Log() << "Keepalive timeout: " << keepalive_timeout;
    util::Log() << "Shutdown timeout: " << shutdown_timeout;
    util::Log() << "Maximum header size: " << max_header_size;
    util::Log() << "Maximum request body size: " << max_body_size;

#ifndef _WIN32
    int sig = 0;
    sigset_t wait_mask;
    sigemptyset(&wait_mask);
    sigaddset(&wait_mask, SIGINT);
    sigaddset(&wait_mask, SIGQUIT);
    sigaddset(&wait_mask, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &wait_mask, nullptr); // only block necessary signals
#endif

    auto service_handler = std::make_unique<server::ServiceHandler>(config);
    auto routing_server = server::Server::CreateServer(ip_address,
                                                       ip_port,
                                                       requested_thread_num,
                                                       keepalive_timeout,
                                                       max_header_size,
                                                       max_body_size);

    routing_server->RegisterServiceHandler(std::move(service_handler));

    if (trial_run)
    {
        util::Log() << "trial run, quitting after successful initialization";
    }
    else
    {
        std::packaged_task<int()> server_task(
            [&]
            {
                routing_server->Run();
                return 0;
            });
        auto future = server_task.get_future();
        std::thread server_thread(std::move(server_task));

#ifndef _WIN32
        util::Log() << "running and waiting for requests";
        if (std::getenv("SIGNAL_PARENT_WHEN_READY"))
        {
            kill(getppid(), SIGUSR1);
        }
        sigwait(&wait_mask, &sig);
        util::Log() << "received signal " << sig;
#else
        // Set console control handler to allow server to be stopped.
        console_shutdown_timeout = std::chrono::seconds(shutdown_timeout);
        SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
        util::Log() << "running and waiting for requests";
        stop_requested.get_future().wait();
        util::Log() << "received console control event";
#endif
        util::Log() << "initiating shutdown";
        routing_server->Stop();
        util::Log() << "waiting up to " << shutdown_timeout << " seconds for open requests";

        auto status = future.wait_for(std::chrono::seconds(shutdown_timeout));

        if (status == std::future_status::ready)
        {
            server_thread.join();
        }
        else
        {
            util::Log(logWARNING) << "Didn't exit within " << shutdown_timeout
                                  << " seconds. Hard abort!";
            std::exit(EXIT_FAILURE);
        }
    }

    util::Log() << "freeing objects";
    routing_server.reset();
    util::Log() << "shutdown completed";
}
catch (const osrm::RuntimeError &e)
{
    util::Log(logERROR) << e.what();
    return e.GetCode();
}
catch (const util::exception &e)
{
    util::Log(logERROR) << e.what();
    return EXIT_FAILURE;
}
catch (const std::bad_alloc &e)
{
    util::DumpMemoryStats();
    util::Log(logWARNING) << "[exception] " << e.what();
    util::Log(logWARNING) << "Please provide more memory or consider using a larger swapfile";
    return EXIT_FAILURE;
}
#ifdef _WIN32
catch (const std::exception &e)
{
    util::Log(logERROR) << "[exception] " << e.what();
    return EXIT_FAILURE;
}
#endif
