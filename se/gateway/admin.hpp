// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file admin.hpp
 *  @brief What the gateway answers out of its own database for one who
 *  is signed in: their sessions and keys, the users, the members of a
 *  company and the log.
 *
 *  Everything here is done with the database and nothing else, on its
 *  thread: the front has found out who asks, and does afterwards what
 *  only it can (closes streams, forgets the cookie, sends an invitation).
 *  What takes more than the database (a new password, a new company, a
 *  message) is the front's own. Design: docs/design/11-gateway.md,
 *  sections 4 and 5.3, and docs/design/15-pdf-and-mail.md, sections 7, 9
 *  and 10.
 */

#ifndef GCSE_GATEWAY_ADMIN_HPP
#define GCSE_GATEWAY_ADMIN_HPP

#include "config.hpp"
#include "store.hpp"

#include <http-message.hpp>

#include <boost/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** Who asks, as the front knows them. */
struct Asker
{
    User user;
    /** Signed in with a browser's cookie; else with a key. */
    bool browser = false;
    std::string session; ///< The handle of that session.
    /** Came with the token of a program that the user let in with a code
     *  (design 22, section 5): as with a whole key. */
    bool device = false;
    /** The key reaches everything its owner does. One that is for one
     *  company, or may do no more than a role, has nothing to do with
     *  what belongs to no company. */
    bool whole_key = false;
    /** What the asker may do in the company that the request is for: the
     *  role of the membership, no more than the key's; empty if none. */
    std::string role;
    std::string request_id;
    /** The address that the request first came from, if that is known. */
    std::string ip;
    /** An issuer whose description has just been read for this request:
     *  a sign-in service at it can be added (see Outcome::issuer_to_read). */
    std::string issuer_read;

    /** Asks as an administrator of the organisation. */
    bool administrator () const
    {
        return user.administrator && (browser || whole_key);
    }
    /** Asks as the one who looks after the server's organisations (design
     *  24, section 2.6). Not with a key: a key is of one organisation. */
    bool owner () const
    {
        return user.server_owner && (browser || device);
    }
    Actor actor () const
    {
        return {user.username, browser ? "browser" : device ? "device" : "key",
                request_id, ip};
    }
};

/** The answer, and what the front has to do now that it is given. */
struct Outcome
{
    gcse::http::Response response;
    /** These users listen to nothing any more. */
    std::vector<std::string> shut_out;
    /** This user listens to this company no more. */
    struct Left
    {
        std::string username;
        std::string company;
    };
    std::vector<Left> left;
    /** These sessions listen to nothing any more, */
    std::vector<std::string> ended_sessions;
    /** and one of them is the asker's own. */
    bool own_session_ended = false;

    /** A link to choose a password with, to be sent from the server's
     *  account before it is answered: the front sends it on a thread of
     *  its own, and the answer says how it went. */
    struct Invite
    {
        User user;
        PasswordLink link;
        MailAccountRecord account;
        /** The answer is a new user's, with the link in it. */
        bool with_user = false;
    };
    std::optional<Invite> invite;

    /** Nothing was done yet: the request adds a sign-in service at this
     *  issuer, or moves one to it, and is the asker's to make. The front
     *  reads the issuer's description on a thread of its own and asks
     *  again with Asker::issuer_read, or answers that it cannot be
     *  read. */
    std::string issuer_to_read;

    /** An organisation was shut: the book hosts of these companies are
     *  stopped, and nobody listens to them any more. */
    std::vector<std::string> stopped;
    /** An organisation is let in again: book hosts are run for these. */
    std::vector<CompanyRecord> started;

    /** The server's owner said yes or no to one who registered: the
     *  person is told by mail from the server's own account before the
     *  owner is answered, and the answer says whether they were. */
    std::optional<Registered> decided;
};

/** The status that a failure of the database's is answered with: 400
 *  where nothing else is said of its code. */
int failure_status_of (const std::string& code);

/** Whether the address (below /api/v1) is one of those answered here. */
bool admin_address (const std::string& rest);

/** What a role in a company may do with mail: send ("mail.send"), and
 *  see to the company's account ("mail.manage"). */
bool may_send_mail (const std::string& role);
bool may_manage_mail (const std::string& role);

/** Answer the request. @a rest is its address below /api/v1. */
Outcome admin_request (Store& store, const Config& config, const Asker& asker,
                       const gcse::http::Request& request, const std::string& rest);

/* The forms of the API that others answer with too. */
boost::json::object user_json (const User& user);
boost::json::object api_key_json (const ApiKey& key);
boost::json::object link_json (const Config& config, const PasswordLink& link);
boost::json::object registration_json (const Registration& registration);
/** The address that a user opens to choose a password. The token is in
 *  the fragment, which a browser sends to no server and no server logs. */
std::string link_address (const Config& config, const PasswordLink& link);

} // namespace gcse::gateway

#endif /* GCSE_GATEWAY_ADMIN_HPP */
