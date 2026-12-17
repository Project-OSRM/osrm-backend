#include "server/connection.hpp"
#include "server/request_handler.hpp"
#include "util/format.hpp"
#include "util/log.hpp"

#include <boost/beast/http/field.hpp>
#include <boost/iostreams/filter/gzip.hpp>
#include <boost/iostreams/filtering_stream.hpp>

#include <chrono>
#include <cstdint>

namespace osrm::server
{

static constexpr short KEEPALIVE_MAX_REQUESTS = 512;

namespace bhttp = boost::beast::http;
using tcp = boost::asio::ip::tcp;

Connection::Connection(tcp::socket socket,
                       RequestHandler &handler,
                       unsigned max_header_size,
                       std::uint64_t max_body_size,
                       short keepalive_timeout,
                       const std::atomic<bool> &shutting_down)
    : stream_(std::move(socket)), request_handler_(handler), max_header_size_(max_header_size),
      max_body_size_(max_body_size), keepalive_timeout_(keepalive_timeout),
      shutting_down_(shutting_down)
{ stream_.expires_after(std::chrono::seconds(keepalive_timeout_)); }

void Connection::start()
{
    // Called on the acceptor's thread. The stream is only used on the connection's strand, so
    // start reading there.
    boost::asio::post(stream_.get_executor(),
                      [self = shared_from_this()]() { self->handle_read(); });
}

void Connection::shutdown()
{
    boost::asio::post(stream_.get_executor(),
                      [self = shared_from_this()]()
                      {
                          // Completes the pending read with operation_aborted, which closes the
                          // connection.
                          if (self->reading_)
                          {
                              self->stream_.cancel();
                          }
                      });
}

void Connection::handle_read()
{
    if (processed_requests_ >= KEEPALIVE_MAX_REQUESTS || shutting_down_)
    {
        handle_close();
        return;
    }

    request_ = {};
    parser_.emplace();
    // Note: The name is a bit of a misnomer, this includes the size of the GET request line.
    // Some people parse huge GET requests for table requests, we need to make this configurable.
    parser_->header_limit(max_header_size_);
    // POST requests carry the query in the body; allow it to grow beyond Beast's 1 MB default.
    parser_->body_limit(max_body_size_);

    stream_.expires_after(std::chrono::seconds(keepalive_timeout_));

    reading_ = true;
    auto self = shared_from_this();
    bhttp::async_read(stream_,
                      message_buffer_,
                      *parser_,
                      [self](boost::beast::error_code ec, std::size_t)
                      {
                          self->reading_ = false;
                          if (!ec && self->shutting_down_)
                          {
                              // The read completed after Stop() but before Stop() could cancel
                              // it. Close the connection without starting the request.
                              self->handle_close();
                          }
                          else if (!ec)
                          {
                              self->request_ = self->parser_->release();
                              self->parser_.reset();
                              self->process_request();
                          }
                          else if (ec == bhttp::error::end_of_stream)
                          {
                              self->handle_close();
                          }
                          else
                          {
                              util::Log(logDEBUG) << "Connection read error: " << ec.message();
                              self->handle_close();
                          }
                      });
}

void Connection::process_request()
{
    response_ = {};
    response_.version(request_.version());

    boost::asio::ip::address remote_address;
    boost::beast::error_code endpoint_ec;
    const auto endpoint = stream_.socket().remote_endpoint(endpoint_ec);
    if (!endpoint_ec)
    {
        remote_address = endpoint.address();
    }

    try
    {
        request_handler_.HandleRequest(request_, response_, remote_address);
    }
    catch (const std::exception &e)
    {
        util::Log(logERROR) << "Request processing error: " << e.what();
        SetInternalServerError(response_);
    }

    // Count this request first, so that the last one served on the connection says "close".
    ++processed_requests_;

    const bool keep_alive = should_keep_alive();
    response_.keep_alive(keep_alive);

    if (keep_alive)
    {
        response_.set(bhttp::field::connection, "keep-alive");
        response_.set("Keep-Alive",
                      std::format("timeout={}, max={}",
                                  keepalive_timeout_,
                                  KEEPALIVE_MAX_REQUESTS - processed_requests_));
    }
    else
    {
        response_.set(bhttp::field::connection, "close");
    }

    const auto compression = determine_compression();
    if (compression != http::no_compression && !response_.body().empty())
    {
        auto compressed = compress_buffers(response_.body(), compression);
        response_.body() = std::move(compressed);

        if (compression == http::gzip_rfc1952)
        {
            response_.set(bhttp::field::content_encoding, "gzip");
        }
        else if (compression == http::deflate_rfc1951)
        {
            response_.set(bhttp::field::content_encoding, "deflate");
        }

        response_.set(bhttp::field::vary, "Accept-Encoding");
    }

    response_.prepare_payload();

    handle_write();
}

void Connection::handle_write()
{
    auto self = shared_from_this();

    stream_.expires_after(std::chrono::seconds(keepalive_timeout_));

    bhttp::async_write(stream_,
                       response_,
                       [self](boost::beast::error_code ec, std::size_t)
                       {
                           if (!ec)
                           {
                               // Do what the response told the client instead of deciding again.
                               if (self->response_.keep_alive())
                               {
                                   self->handle_read();
                               }
                               else
                               {
                                   self->handle_close();
                               }
                           }
                           else
                           {
                               util::Log(logDEBUG) << "Connection write error: " << ec.message();
                           }
                       });
}

void Connection::handle_close()
{
    boost::beast::error_code ec;
    (void)stream_.socket().shutdown(tcp::socket::shutdown_send, ec);

    // Don't worry about shutdown errors
    if (ec && ec != boost::beast::errc::not_connected)
    {
        util::Log(logDEBUG) << "Connection shutdown error: " << ec.message();
    }
}

http::compression_type Connection::determine_compression()
{
    // Check Accept-Encoding header
    auto it = request_.find(bhttp::field::accept_encoding);
    if (it == request_.end())
    {
        return http::no_compression;
    }

    std::string accept_encoding(it->value());

    // Prefer gzip over deflate (following HTTP best practices)
    if (accept_encoding.find("gzip") != std::string::npos)
    {
        return http::gzip_rfc1952;
    }
    else if (accept_encoding.find("deflate") != std::string::npos)
    {
        return http::deflate_rfc1951;
    }

    return http::no_compression;
}

bool Connection::should_keep_alive() const
{
    if (!request_.keep_alive())
    {
        return false;
    }

    if (processed_requests_ >= KEEPALIVE_MAX_REQUESTS)
    {
        return false;
    }

    // During shutdown, close the connection after the response instead of waiting for another
    // request.
    return !shutting_down_;
}

std::vector<char> Connection::compress_buffers(const std::vector<char> &uncompressed_data,
                                               const http::compression_type compression_type)
{
    namespace bio = boost::iostreams;

    std::vector<char> compressed_data;
    bio::filtering_ostream compressor;

    if (compression_type == http::gzip_rfc1952)
    {
        bio::gzip_params params;
        params.level = bio::zlib::best_speed;
        compressor.push(bio::gzip_compressor(params));
    }
    else if (compression_type == http::deflate_rfc1951)
    {
        bio::gzip_params params;
        params.level = bio::zlib::best_speed;
        params.noheader = true; // deflate = gzip without header
        compressor.push(bio::gzip_compressor(params));
    }
    else
    {
        return uncompressed_data; // No compression
    }

    compressor.push(bio::back_inserter(compressed_data));
    compressor.write(uncompressed_data.data(), uncompressed_data.size());
    bio::close(compressor);

    return compressed_data;
}
} // namespace osrm::server
