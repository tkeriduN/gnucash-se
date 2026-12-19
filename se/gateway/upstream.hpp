// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file upstream.hpp
 *  @brief One request to a book host, over its socket, and its answer:
 *  whole, or as a stream that is passed on as it comes.
 *  Design: docs/design/11-gateway.md, section 7.
 */

#ifndef GCSE_GATEWAY_UPSTREAM_HPP
#define GCSE_GATEWAY_UPSTREAM_HPP

#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gcse::gateway
{

struct UpstreamRequest
{
    std::string socket;  ///< Where the book host listens.
    std::string method;
    std::string target;  ///< The path and the query, as they came.
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

struct UpstreamLimits
{
    std::chrono::milliseconds connect {5000};
    /** For the whole answer: a book host has no limit of its own while
     *  the engine works. */
    std::chrono::milliseconds answer {120000};
    /** For the answer to an import of a company's books. */
    std::chrono::milliseconds sie_import {1800000};
    /** For a report as a PDF: each takes a book host up to a minute, and
     *  a few may be before it in the line. */
    std::chrono::milliseconds pdf {420000};
    size_t body = 64 * 1024 * 1024;
};

enum class UpstreamFailure
{
    None,
    NotReached, ///< The book host was never given the request.
    Lost,       ///< It was given the request; no whole answer came.
    TooLarge,   ///< The answer is more than is passed on.
};

struct UpstreamAnswer
{
    UpstreamFailure failure = UpstreamFailure::None;
    int status = 0;
    /** As the book host gave them, names in lower case. */
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    /** What the book host said the length is; for the answer to HEAD. */
    std::optional<size_t> content_length;

    const std::string* header (const std::string& name) const;
};

/** An answer that goes on for as long as both ends listen. */
class UpstreamStream
{
public:
    virtual ~UpstreamStream () = default;
    /** Pass on what comes: @a bytes for every piece, @a ended once when
     *  the book host has closed. */
    virtual void pump (std::function<void (std::string)> bytes,
                       std::function<void ()> ended) = 0;
    /** Stop listening. */
    virtual void close () = 0;
};

/** Send the request. Exactly one of the two is called, on the network
 *  thread: @a answered with the whole answer or with why there is none;
 *  or @a streaming, if the answer is a stream of events, with its head
 *  and the stream itself. */
void ask_book_host (boost::asio::io_context& net, UpstreamRequest request,
                    UpstreamLimits limits,
                    std::function<void (UpstreamAnswer)> answered,
                    std::function<void (UpstreamAnswer,
                                        std::shared_ptr<UpstreamStream>)> streaming);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_UPSTREAM_HPP */
