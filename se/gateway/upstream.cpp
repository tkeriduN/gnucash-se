// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "upstream.hpp"

#include <boost/asio/local/stream_protocol.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>

#include <algorithm>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace bhttp = boost::beast::http;
using local = asio::local::stream_protocol;

namespace gcse::gateway
{

const std::string*
UpstreamAnswer::header (const std::string& name) const
{
    for (const auto& [key, value] : headers)
        if (key == name)
            return &value;
    return nullptr;
}

namespace
{

std::string
lower (std::string text)
{
    for (auto& letter : text)
        if (letter >= 'A' && letter <= 'Z')
            letter = static_cast<char> (letter - 'A' + 'a');
    return text;
}

/* One request and its answer. Each one has a connection of its own: a
 * connection that is used again can be closed by the book host just as
 * the next request is sent on it, and a request that changes something
 * cannot then be sent again without risk of doing it twice. */
class Call : public UpstreamStream, public std::enable_shared_from_this<Call>
{
public:
    Call (asio::io_context& net, UpstreamRequest request, UpstreamLimits limits,
          std::function<void (UpstreamAnswer)> answered,
          std::function<void (UpstreamAnswer, std::shared_ptr<UpstreamStream>)>
              streaming)
        : m_stream {net}, m_request {std::move (request)}, m_limits {limits},
          m_answered {std::move (answered)}, m_streaming {std::move (streaming)}
    {
    }

    void start ()
    {
        m_stream.expires_after (m_limits.connect);
        m_stream.async_connect (
            local::endpoint {m_request.socket},
            [self = shared_from_this ()] (beast::error_code failure)
            {
                if (failure)
                    return self->fail (UpstreamFailure::NotReached);
                self->send ();
            });
    }

    /* --- UpstreamStream ------------------------------------------------ */

    void pump (std::function<void (std::string)> bytes,
               std::function<void ()> ended) override
    {
        m_bytes = std::move (bytes);
        m_ended = std::move (ended);
        /* What came with the head is the beginning of the stream. */
        if (m_buffer.size () > 0)
        {
            auto first {beast::buffers_to_string (m_buffer.data ())};
            m_buffer.consume (m_buffer.size ());
            m_bytes (std::move (first));
        }
        m_stream.expires_never ();
        read_more ();
    }

    void close () override
    {
        m_closed = true;
        beast::error_code ignored;
        m_stream.socket ().shutdown (local::socket::shutdown_both, ignored);
        m_stream.close ();
    }

private:
    void send ()
    {
        m_message.method_string (m_request.method);
        m_message.target (m_request.target);
        m_message.version (11);
        for (const auto& [name, value] : m_request.headers)
            m_message.set (name, value);
        /* One request on the connection, and the book host closes it. */
        m_message.keep_alive (false);
        m_message.body () = std::move (m_request.body);
        m_message.prepare_payload ();
        m_stream.expires_after (m_limits.answer);
        bhttp::async_write (
            m_stream, m_message,
            [self = shared_from_this ()] (beast::error_code failure, size_t)
            {
                if (failure)
                    return self->fail (UpstreamFailure::Lost);
                self->read_head ();
            });
    }

    void read_head ()
    {
        m_parser.body_limit (m_limits.body);
        /* The answer to HEAD says a length and has no body. */
        if (m_request.method == "HEAD")
            m_parser.skip (true);
        bhttp::async_read_header (
            m_stream, m_buffer, m_parser,
            [self = shared_from_this ()] (beast::error_code failure, size_t)
            {
                if (failure)
                    return self->fail (UpstreamFailure::Lost);
                self->head_read ();
            });
    }

    void head_read ()
    {
        const auto& message {m_parser.get ()};
        m_answer.status = static_cast<int> (message.result_int ());
        for (const auto& field : message)
            m_answer.headers.emplace_back (lower (std::string {field.name_string ()}),
                                           std::string {field.value ()});
        if (auto length {m_parser.content_length ()})
            m_answer.content_length = static_cast<size_t> (*length);
        auto type {m_answer.header ("content-type")};
        if (m_answer.status == 200 && type &&
            type->rfind ("text/event-stream", 0) == 0 && m_request.method == "GET")
        {
            auto streaming {std::move (m_streaming)};
            m_answered = nullptr;
            m_streaming = nullptr;
            return streaming (std::move (m_answer), shared_from_this ());
        }
        bhttp::async_read (
            m_stream, m_buffer, m_parser,
            [self = shared_from_this ()] (beast::error_code failure, size_t)
            {
                if (failure == bhttp::error::body_limit)
                    return self->fail (UpstreamFailure::TooLarge);
                if (failure)
                    return self->fail (UpstreamFailure::Lost);
                self->m_answer.body = std::move (self->m_parser.get ().body ());
                self->done ();
            });
    }

    void read_more ()
    {
        m_stream.async_read_some (
            asio::buffer (m_piece),
            [self = shared_from_this ()] (beast::error_code failure, size_t count)
            {
                if (self->m_closed)
                    return;
                if (failure)
                {
                    auto ended {std::move (self->m_ended)};
                    self->m_bytes = nullptr;
                    self->m_ended = nullptr;
                    self->close ();
                    if (ended)
                        ended ();
                    return;
                }
                self->m_bytes (std::string {self->m_piece, count});
                if (!self->m_closed)
                    self->read_more ();
            });
    }

    void fail (UpstreamFailure why)
    {
        m_answer = {};
        m_answer.failure = why;
        done ();
    }

    void done ()
    {
        beast::error_code ignored;
        m_stream.socket ().shutdown (local::socket::shutdown_both, ignored);
        m_stream.close ();
        auto answered {std::move (m_answered)};
        m_answered = nullptr;
        m_streaming = nullptr;
        if (answered)
            answered (std::move (m_answer));
    }

    beast::basic_stream<local> m_stream;
    UpstreamRequest m_request;
    UpstreamLimits m_limits;
    std::function<void (UpstreamAnswer)> m_answered;
    std::function<void (UpstreamAnswer, std::shared_ptr<UpstreamStream>)> m_streaming;
    bhttp::request<bhttp::string_body> m_message;
    bhttp::response_parser<bhttp::string_body> m_parser;
    beast::flat_buffer m_buffer;
    UpstreamAnswer m_answer;
    /* A stream. */
    std::function<void (std::string)> m_bytes;
    std::function<void ()> m_ended;
    char m_piece[8192];
    bool m_closed = false;
};

} // namespace

void
ask_book_host (asio::io_context& net, UpstreamRequest request, UpstreamLimits limits,
               std::function<void (UpstreamAnswer)> answered,
               std::function<void (UpstreamAnswer, std::shared_ptr<UpstreamStream>)>
                   streaming)
{
    std::make_shared<Call> (net, std::move (request), limits, std::move (answered),
                            std::move (streaming))
        ->start ();
}

} // namespace gcse::gateway
