#ifndef SERVER_HPP
#define SERVER_HPP

#include "server/connection.hpp"
#include "server/request_handler.hpp"
#include "server/service_handler.hpp"

#include "util/log.hpp"

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>

#include <zlib.h>

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace osrm::server
{

class Server : public std::enable_shared_from_this<Server>
{
  public:
    // Note: returns a shared instead of a unique ptr as it is captured in a lambda somewhere else
    static std::shared_ptr<Server> CreateServer(std::string &ip_address,
                                                int ip_port,
                                                unsigned requested_num_threads,
                                                short keepalive_timeout,
                                                unsigned max_header_size,
                                                std::uint64_t max_body_size)
    {
        util::Log() << "HTTP/1.1 server using Boost.Beast, compression by zlib " << zlibVersion();
        // Only clamp to the actual hardware thread count here: an explicit --threads is allowed
        // to exceed a container's cgroup CPU quota (osrm-routed only uses the quota to pick a
        // *default*, see util::GetAvailableThreads).
        const unsigned hardware_threads = std::max(1u, std::thread::hardware_concurrency());
        const unsigned real_num_threads = std::min(hardware_threads, requested_num_threads);
        return std::make_shared<Server>(ip_address,
                                        ip_port,
                                        real_num_threads,
                                        keepalive_timeout,
                                        max_header_size,
                                        max_body_size);
    }

    explicit Server(const std::string &address,
                    const int port,
                    const unsigned thread_pool_size,
                    const short keepalive_timeout,
                    const unsigned max_header_size,
                    const std::uint64_t max_body_size)
        : thread_pool_size(thread_pool_size), keepalive_timeout(keepalive_timeout),
          max_header_size(max_header_size), max_body_size(max_body_size),
          io_context(thread_pool_size), work_guard(boost::asio::make_work_guard(io_context)),
          accept_context(1), acceptor(accept_context)
    {
        boost::beast::error_code ec;

        // Create endpoint
        boost::asio::ip::tcp::resolver resolver(io_context);
        auto const results = resolver.resolve(address, std::to_string(port));
        if (results.empty())
        {
            throw std::runtime_error("Failed to resolve address: " + address + ":" +
                                     std::to_string(port));
        }

        boost::asio::ip::tcp::endpoint endpoint = *results.begin();

        // Open the acceptor
        (void)acceptor.open(endpoint.protocol(), ec);
        if (ec)
        {
            throw std::runtime_error("Failed to open acceptor: " + ec.message());
        }

        // Allow address reuse
        (void)acceptor.set_option(boost::asio::socket_base::reuse_address(true), ec);
        if (ec)
        {
            util::Log(logWARNING) << "Failed to set reuse_address: " << ec.message();
        }

#ifdef SO_REUSEPORT
        // Set SO_REUSEPORT if available (Linux)
        const int option = 1;
        if (::setsockopt(
                acceptor.native_handle(), SOL_SOCKET, SO_REUSEPORT, &option, sizeof(option)) < 0)
        {
            util::Log(logWARNING) << "Failed to set SO_REUSEPORT";
        }
#endif

        // Bind to the address
        (void)acceptor.bind(endpoint, ec);
        if (ec)
        {
            throw std::runtime_error("Failed to bind to address: " + ec.message());
        }

        // Start listening
        (void)acceptor.listen(boost::asio::socket_base::max_listen_connections, ec);
        if (ec)
        {
            throw std::runtime_error("Failed to listen: " + ec.message());
        }

        util::Log() << "Listening on: " << acceptor.local_endpoint();
    }

    void Run()
    {
        // Start accepting connections
        DoAccept();

        // Create and run threads for the io_context. The acceptor has a thread of its own, so
        // that Stop() closes it even while every worker is busy with a request.
        std::vector<std::thread> threads;
        threads.reserve(thread_pool_size + 1);
        threads.emplace_back([this]() { accept_context.run(); });
        for (unsigned i = 0; i < thread_pool_size; ++i)
        {
            threads.emplace_back([this]() { io_context.run(); });
        }

        // Wait for all threads to complete
        for (auto &thread : threads)
        {
            if (thread.joinable())
            {
                thread.join();
            }
        }
    }

    // Stops accepting connections and closes the idle ones. Requests that are already being
    // processed are answered with "Connection: close". Run() returns once all of them are done.
    // Safe to call more than once and from any thread.
    void Stop()
    {
        // Set right away, so that requests that are being processed are answered with
        // "Connection: close" and requests that have been read but not started are dropped,
        // even when every worker is busy.
        if (shutting_down.exchange(true))
        {
            return;
        }

        // The acceptor runs on its own thread. Posting to it avoids a race with async_accept
        // and with the registration of new connections in OnAccept.
        boost::asio::post(accept_context,
                          [self = shared_from_this()]()
                          {
                              boost::beast::error_code ec;
                              (void)self->acceptor.close(ec);
                              if (ec)
                              {
                                  util::Log(logDEBUG) << "Error closing acceptor: " << ec.message();
                              }

                              for (const auto &weak_connection : self->connections)
                              {
                                  if (auto connection = weak_connection.lock())
                                  {
                                      connection->shutdown();
                                  }
                              }
                              self->connections.clear();

                              // Lets the workers return from Run() once the open connections
                              // are done.
                              self->work_guard.reset();
                          });
    }

    void RegisterServiceHandler(std::unique_ptr<ServiceHandlerInterface> service_handler_)
    { request_handler.RegisterServiceHandler(std::move(service_handler_)); }

  private:
    void DoAccept()
    {
        // The new connection gets its own strand
        acceptor.async_accept(boost::asio::make_strand(io_context),
                              [weak_self = std::weak_ptr<Server>(shared_from_this())](
                                  boost::beast::error_code ec, boost::asio::ip::tcp::socket socket)
                              {
                                  if (auto self = weak_self.lock())
                                  {
                                      self->OnAccept(ec, std::move(socket));
                                  }
                              });
    }

    void OnAccept(boost::beast::error_code ec, boost::asio::ip::tcp::socket socket)
    {
        if (shutting_down)
        {
            // Accepted just before Stop() closed the acceptor; the socket is closed when it goes
            // out of scope.
            return;
        }

        if (!ec)
        {
            // Create the connection and start it
            auto connection = std::make_shared<Connection>(std::move(socket),
                                                           request_handler,
                                                           max_header_size,
                                                           max_body_size,
                                                           keepalive_timeout,
                                                           shutting_down);

            // Only accessed on the acceptor's thread, like in Stop(). Closed connections are
            // pruned whenever the list has doubled, so this stays amortized constant time.
            if (connections.size() >= next_prune_size)
            {
                std::erase_if(connections, [](const auto &weak) { return weak.expired(); });
                next_prune_size = std::max<std::size_t>(64, 2 * connections.size());
            }
            connections.push_back(connection);

            connection->start();
        }
        else if (ec != boost::asio::error::operation_aborted)
        {
            util::Log(logERROR) << "Accept error: " << ec.message();
        }

        // Accept another connection
        if (acceptor.is_open())
        {
            DoAccept();
        }
    }

    RequestHandler request_handler;
    unsigned thread_pool_size;
    short keepalive_timeout;
    unsigned max_header_size;
    std::uint64_t max_body_size;
    boost::asio::io_context io_context;
    // Keeps the workers running while the acceptor, which uses accept_context, waits for
    // connections.
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type> work_guard;
    boost::asio::io_context accept_context;
    boost::asio::ip::tcp::acceptor acceptor;
    std::atomic<bool> shutting_down = false;
    std::vector<std::weak_ptr<Connection>> connections;
    std::size_t next_prune_size = 64;
};

} // namespace osrm::server

#endif // SERVER_HPP
