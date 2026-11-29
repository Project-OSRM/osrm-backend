#ifndef CONNECTION_HPP
#define CONNECTION_HPP

#include "server/http/compression_type.hpp"

#include <boost/asio.hpp>
#include <boost/asio/dispatch.hpp>
#include <boost/asio/strand.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <boost/config.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace osrm::server
{

class RequestHandler;

/// Represents a single HTTP connection using Boost.Beast
class Connection : public std::enable_shared_from_this<Connection>
{
  public:
    explicit Connection(boost::asio::ip::tcp::socket socket,
                        RequestHandler &handler,
                        unsigned max_header_size,
                        std::uint64_t max_body_size,
                        short keepalive_timeout,
                        const std::atomic<bool> &shutting_down);

    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;

    /// Start the first asynchronous operation for the connection, on the connection's strand.
    void start();

    /// Close the connection if it is waiting for a request. A request that is being processed
    /// is still answered, with "Connection: close".
    void shutdown();

  private:
    void handle_read();
    void process_request();
    void handle_write();
    void handle_close();

    http::compression_type determine_compression();
    std::vector<char> compress_buffers(const std::vector<char> &uncompressed_data,
                                       const http::compression_type compression_type);
    bool should_keep_alive() const;

    boost::beast::tcp_stream stream_;

    boost::beast::flat_buffer message_buffer_;

    boost::beast::http::request<boost::beast::http::string_body> request_;

    // The parser is created per request; we need to reset it multiple times on each connection
    std::optional<boost::beast::http::request_parser<boost::beast::http::string_body>> parser_;

    boost::beast::http::response<boost::beast::http::vector_body<char>> response_;

    RequestHandler &request_handler_;

    unsigned max_header_size_;
    std::uint64_t max_body_size_;
    short keepalive_timeout_;
    short processed_requests_ = 0;
    const std::atomic<bool> &shutting_down_;
    bool reading_ = false;
};

} // namespace osrm::server

#endif // CONNECTION_HPP
