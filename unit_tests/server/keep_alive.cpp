#include "server/server.hpp"

#include "server/api/parsed_url.hpp"
#include "server/service_handler.hpp"

#include "util/json_container.hpp"

#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/test/test_tools.hpp>
#include <boost/test/unit_test.hpp>

#include <chrono>
#include <cstdint>
#include <format>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <string>

BOOST_AUTO_TEST_SUITE(server_keep_alive)

using namespace osrm;
using namespace osrm::server;

namespace bhttp = boost::beast::http;
using tcp = boost::asio::ip::tcp;

namespace
{

constexpr auto WAIT_TIMEOUT = std::chrono::seconds(10);

// Far more than the socket buffers of both ends hold, so that most of the response is still being
// written when the client has read the headers.
constexpr std::size_t LARGE_BODY_SIZE = 16 * 1024 * 1024;

struct OkServiceHandler final : ServiceHandlerInterface
{
    engine::Status RunQuery(api::ParsedURL, engine::api::ResultT &result) override
    {
        result = util::json::Object();
        std::get<util::json::Object>(result).values["code"] = "Ok";
        return engine::Status::Ok;
    }

    engine::Status
    RunQuery(api::ParsedURL parsed_url, const std::string &, engine::api::ResultT &result) override
    { return RunQuery(std::move(parsed_url), result); }
};

struct LargeResponseServiceHandler final : ServiceHandlerInterface
{
    engine::Status RunQuery(api::ParsedURL, engine::api::ResultT &result) override
    {
        result = std::string(LARGE_BODY_SIZE, 'x');
        return engine::Status::Ok;
    }

    engine::Status
    RunQuery(api::ParsedURL parsed_url, const std::string &, engine::api::ResultT &result) override
    { return RunQuery(std::move(parsed_url), result); }
};

// Stops the server also when a failed check leaves the test case early.
struct StopOnExit
{
    ~StopOnExit() { server->Stop(); }

    std::shared_ptr<Server> server;
};

// Runs the read that `start` begins, giving up after WAIT_TIMEOUT so that a failing test doesn't
// hang.
template <typename Start>
boost::beast::error_code runRead(boost::beast::tcp_stream &stream, Start start)
{
    boost::beast::error_code result;
    stream.expires_after(WAIT_TIMEOUT);
    start([&result](boost::beast::error_code ec, std::size_t) { result = ec; });
    auto &io_context = static_cast<boost::asio::io_context &>(stream.get_executor().context());
    io_context.restart();
    io_context.run();
    return result;
}

boost::beast::error_code readResponse(boost::beast::tcp_stream &stream,
                                      boost::beast::flat_buffer &buffer,
                                      bhttp::response<bhttp::string_body> &response)
{
    return runRead(stream,
                   [&](auto handler) { bhttp::async_read(stream, buffer, response, handler); });
}

} // namespace

// A client that reuses a connection until a response says "close" must never have a request fail.
BOOST_AUTO_TEST_CASE(last_response_on_a_connection_says_close)
{
    // The number of requests that osrm-routed serves on one connection, see docs/http.md.
    constexpr int MAX_REQUESTS = 512;
    constexpr short KEEPALIVE_TIMEOUT = 30;

    boost::asio::io_context io_context;
    const auto address = boost::asio::ip::make_address("127.0.0.1");
    const auto port = tcp::acceptor(io_context, tcp::endpoint(address, 0)).local_endpoint().port();

    auto server = std::make_shared<Server>(
        address.to_string(), port, 1, KEEPALIVE_TIMEOUT, 8 * 1024, 1024 * 1024);
    server->RegisterServiceHandler(std::make_unique<OkServiceHandler>());
    auto run = std::async(std::launch::async, [server]() { server->Run(); });
    const StopOnExit stop{server};

    std::optional<boost::beast::tcp_stream> stream;
    boost::beast::flat_buffer buffer;
    int served_on_connection = 0;
    for (int request_number = 1; request_number <= MAX_REQUESTS + 1; ++request_number)
    {
        BOOST_TEST_CONTEXT("request " << request_number)
        {
            if (!stream)
            {
                stream.emplace(io_context);
                stream->connect(tcp::endpoint(address, port));
                buffer.clear();
                served_on_connection = 0;
            }

            bhttp::request<bhttp::empty_body> request{
                bhttp::verb::get, "/route/v1/driving/1,2;3,4", 11};
            request.set(bhttp::field::host, "localhost");
            boost::beast::error_code ec;
            bhttp::write(*stream, request, ec);
            BOOST_REQUIRE_MESSAGE(!ec, ec.message());
            bhttp::response<bhttp::string_body> response;
            ec = readResponse(*stream, buffer, response);
            BOOST_REQUIRE_MESSAGE(!ec, ec.message());
            BOOST_REQUIRE(response.result() == bhttp::status::ok);

            // "max" counts the requests that the server still accepts after this one.
            const int requests_left = MAX_REQUESTS - ++served_on_connection;
            if (requests_left > 0)
            {
                BOOST_REQUIRE_EQUAL(response[bhttp::field::connection], "keep-alive");
                if (requests_left == 1 || requests_left == MAX_REQUESTS - 1)
                {
                    BOOST_CHECK_EQUAL(
                        response["Keep-Alive"],
                        std::format("timeout={}, max={}", KEEPALIVE_TIMEOUT, requests_left));
                }
            }
            else
            {
                BOOST_CHECK_EQUAL(response[bhttp::field::connection], "close");
                BOOST_CHECK_EQUAL(response.count("Keep-Alive"), 0);
            }

            if (response[bhttp::field::connection] == "close")
            {
                stream.reset();
            }
        }
    }
}

// Stop() lands after a response's headers say "keep-alive" and before its write ends. The client
// must still get the whole response, and then the server must close the connection.
BOOST_AUTO_TEST_CASE(stop_during_the_write_closes_the_connection_after_the_response)
{
    // Far above WAIT_TIMEOUT, so a connection that waits for another request fails the test.
    constexpr short KEEPALIVE_TIMEOUT = 60;

    boost::asio::io_context io_context;
    const auto address = boost::asio::ip::make_address("127.0.0.1");
    const auto port = tcp::acceptor(io_context, tcp::endpoint(address, 0)).local_endpoint().port();

    auto server = std::make_shared<Server>(
        address.to_string(), port, 1, KEEPALIVE_TIMEOUT, 8 * 1024, 1024 * 1024);
    server->RegisterServiceHandler(std::make_unique<LargeResponseServiceHandler>());
    auto run = std::async(std::launch::async, [server]() { server->Run(); });
    const StopOnExit stop{server};

    boost::beast::tcp_stream stream(io_context);
    stream.socket().open(tcp::v4());
    // A small receive window keeps most of the response in the server's write.
    stream.socket().set_option(boost::asio::socket_base::receive_buffer_size(16 * 1024));
    stream.connect(tcp::endpoint(address, port));

    bhttp::request<bhttp::empty_body> request{bhttp::verb::get, "/route/v1/driving/1,2;3,4", 11};
    request.set(bhttp::field::host, "localhost");
    bhttp::write(stream, request);

    boost::beast::flat_buffer buffer;
    bhttp::response_parser<bhttp::string_body> parser;
    parser.body_limit(std::numeric_limits<std::uint64_t>::max());
    BOOST_REQUIRE(!runRead(
        stream, [&](auto handler) { bhttp::async_read_header(stream, buffer, parser, handler); }));
    BOOST_REQUIRE_EQUAL(parser.get()[bhttp::field::connection], "keep-alive");

    server->Stop();

    BOOST_REQUIRE(!runRead(
        stream, [&](auto handler) { bhttp::async_read(stream, buffer, parser, handler); }));
    BOOST_CHECK_EQUAL(parser.get().body().size(), LARGE_BODY_SIZE);

    bhttp::response<bhttp::string_body> next;
    const auto ec = readResponse(stream, buffer, next);
    BOOST_CHECK(ec == bhttp::error::end_of_stream || ec == boost::asio::error::eof ||
                ec == boost::asio::error::connection_reset);
    BOOST_CHECK(run.wait_for(WAIT_TIMEOUT) == std::future_status::ready);
}

BOOST_AUTO_TEST_SUITE_END()
