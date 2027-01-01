// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "https.hpp"

#include <sys/socket.h>

#include <algorithm>
#include <memory>

#include <curl/curl.h>

#include "mail.hpp"
#include "oidc.hpp"

namespace gcse::gateway::https
{

namespace
{

struct Transfer
{
    const Options* options = nullptr;
    std::string body;
    bool refused_private = false;
    bool too_large = false;
};

/* The address that libcurl connects to is the one checked: a name that
 * gives another address the second time it is asked changes nothing.
 * The socket is closed in the book hosts that the gateway starts. */
curl_socket_t
open_socket (void* data, curlsocktype, curl_sockaddr* address)
{
    auto* transfer {static_cast<Transfer*> (data)};
    if (!transfer->options->allow_private_hosts &&
        mail::private_address (&address->addr))
    {
        transfer->refused_private = true;
        return CURL_SOCKET_BAD;
    }
    return ::socket (address->family, address->socktype | SOCK_CLOEXEC, address->protocol);
}

size_t
take (char* data, size_t size, size_t count, void* user)
{
    auto* transfer {static_cast<Transfer*> (user)};
    auto more {size * count};
    if (transfer->body.size () + more > transfer->options->most)
    {
        transfer->too_large = true;
        return 0; /* Which ends the transfer. */
    }
    transfer->body.append (data, more);
    return more;
}

Failure
refused (const char* code, std::string detail)
{
    /* On one line, and no longer than a log line should be. */
    for (auto& c : detail)
        if (static_cast<unsigned char> (c) < ' ')
            c = ' ';
    if (detail.size () > 300)
        detail.resize (300);
    return {code, std::move (detail), ""};
}

Result<Answer>
ask (const std::string& address, const std::string* form,
     const std::optional<std::pair<std::string, std::string>>& basic,
     const Options& options)
{
    if (!oidc::https_address (address))
        return std::unexpected (refused ("failed", "It is not an https address."));
    Transfer transfer;
    transfer.options = &options;
    char error[CURL_ERROR_SIZE] {};
    auto timeout {static_cast<long> (std::clamp (options.timeout, 1, 120))};

    std::unique_ptr<CURL, decltype (&curl_easy_cleanup)> curl {curl_easy_init (),
                                                               curl_easy_cleanup};
    if (!curl)
        return std::unexpected (refused ("failed", "libcurl could not be started"));
    CURL* handle {curl.get ()};
    curl_slist* list {curl_slist_append (nullptr, "Accept: application/json")};
    std::unique_ptr<curl_slist, decltype (&curl_slist_free_all)> headers {
        list, curl_slist_free_all};

    curl_easy_setopt (handle, CURLOPT_URL, address.c_str ());
    /* HTTPS and nothing else, past no proxy, to where it was asked and
     * nowhere that the answer points, and TLS that holds. */
    curl_easy_setopt (handle, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt (handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt (handle, CURLOPT_PROXY, "");
    curl_easy_setopt (handle, CURLOPT_NOPROXY, "*");
    curl_easy_setopt (handle, CURLOPT_SSLVERSION, static_cast<long> (CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt (handle, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt (handle, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!options.ca_file.empty ())
        curl_easy_setopt (handle, CURLOPT_CAINFO, options.ca_file.c_str ());
    /* Nothing of the user's own: no .netrc, no cookies kept. */
    curl_easy_setopt (handle, CURLOPT_NETRC, static_cast<long> (CURL_NETRC_IGNORED));
    curl_easy_setopt (handle, CURLOPT_HTTPHEADER, headers.get ());
    curl_easy_setopt (handle, CURLOPT_USERAGENT, "gcse-gateway");
    if (form)
    {
        curl_easy_setopt (handle, CURLOPT_POST, 1L);
        curl_easy_setopt (handle, CURLOPT_POSTFIELDS, form->c_str ());
        curl_easy_setopt (handle, CURLOPT_POSTFIELDSIZE_LARGE,
                          static_cast<curl_off_t> (form->size ()));
    }
    if (basic)
    {
        curl_easy_setopt (handle, CURLOPT_HTTPAUTH, static_cast<long> (CURLAUTH_BASIC));
        curl_easy_setopt (handle, CURLOPT_USERNAME, basic->first.c_str ());
        curl_easy_setopt (handle, CURLOPT_PASSWORD, basic->second.c_str ());
    }
    curl_easy_setopt (handle, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt (handle, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt (handle, CURLOPT_OPENSOCKETFUNCTION, open_socket);
    curl_easy_setopt (handle, CURLOPT_OPENSOCKETDATA, &transfer);
    curl_easy_setopt (handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt (handle, CURLOPT_CONNECTTIMEOUT, std::min (5L, timeout));
    curl_easy_setopt (handle, CURLOPT_TIMEOUT, timeout);
    curl_easy_setopt (handle, CURLOPT_ERRORBUFFER, error);

    auto result {curl_easy_perform (handle)};
    Answer answer;
    curl_easy_getinfo (handle, CURLINFO_RESPONSE_CODE, &answer.status);
    if (result == CURLE_OK)
    {
        answer.body = std::move (transfer.body);
        return answer;
    }
    std::string why {error[0] ? error : curl_easy_strerror (result)};
    if (transfer.refused_private)
        return std::unexpected (refused (
            "private-host", "The server is on a private network, which the gateway's "
                            "settings do not allow."));
    if (transfer.too_large)
        return std::unexpected (refused ("too-large", "The answer is longer than is read."));
    switch (result)
    {
    case CURLE_OPERATION_TIMEDOUT:
        return std::unexpected (refused ("no-answer", why));
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_USE_SSL_FAILED:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
        return std::unexpected (refused ("tls", why));
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:
        return std::unexpected (refused ("unreachable", why));
    default:
        return std::unexpected (refused ("failed", why));
    }
}

} // namespace

Result<Answer>
get (const std::string& address, const Options& options)
{
    return ask (address, nullptr, std::nullopt, options);
}

Result<Answer>
post_form (const std::string& address,
           const std::vector<std::pair<std::string, std::string>>& fields,
           const std::optional<std::pair<std::string, std::string>>& basic,
           const Options& options)
{
    std::string form;
    for (const auto& [name, value] : fields)
        form += (form.empty () ? "" : "&") + oidc::url_encoded (name) + "=" +
            oidc::url_encoded (value);
    return ask (address, &form, basic, options);
}

} // namespace gcse::gateway::https
