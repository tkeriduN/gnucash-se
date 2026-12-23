// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file json-fields.hpp
 *  @brief One description of what a structure has, for all the ways it is
 *  written as JSON: kept in the storage, answered by the API and read from
 *  a request.
 *
 *  A structure is described by its Fields:
 *
 *      template <> struct gcse::Fields<Address>
 *      {
 *          static constexpr auto list = std::make_tuple (
 *              field ("street", &Address::street, 200),
 *              field ("country", &Address::country, 2));
 *      };
 *
 *  Texts, whole numbers, true and false, lists, maps by text, optionals and
 *  structures that are described themselves are known. The fields are
 *  written in the order of the list, so that the same content is always
 *  the same text.
 *
 *  Design: docs/design/16-invoices.md.
 */

#ifndef GCSE_JSON_FIELDS_HPP
#define GCSE_JSON_FIELDS_HPP

#include "gcse-core.hpp"
#include "invoice-types.hpp"

#include <boost/json.hpp>

#include <concepts>
#include <cstdint>
#include <ctime>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace gcse
{

template <typename Owner, typename Value> struct FieldOf
{
    const char* name;
    Value Owner::*member;
    size_t most; ///< Bytes in a text, or how many there may be in a list.
    bool only_out; ///< Said, and never read from a request.
};

template <typename Owner, typename Value>
constexpr FieldOf<Owner, Value>
field (const char* name, Value Owner::*member, size_t most = 1000)
{
    return {name, member, most, false};
}

/** What the server works out. */
template <typename Owner, typename Value>
constexpr FieldOf<Owner, Value>
told (const char* name, Value Owner::*member)
{
    return {name, member, 0, true};
}

template <typename T> struct Fields;

template <typename T>
concept Described = requires { Fields<T>::list; };

/** Whether what is empty is left out ("kept"), or only what is missing
 *  ("told"): false and 0 are answers too. */
enum class Style
{
    Kept,
    Told,
};

/* --- Out -------------------------------------------------------------- */

template <Described T> boost::json::object to_object (const T& what, Style style);

inline boost::json::value
to_value (const std::string& text, Style)
{
    return boost::json::value (text);
}

inline boost::json::value
to_value (const Moment& moment, Style style)
{
    if (style == Style::Kept)
        return boost::json::value (moment.seconds);
    std::time_t seconds {moment.seconds};
    std::tm parts {};
    gmtime_r (&seconds, &parts);
    char text[32];
    auto length {std::strftime (text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &parts)};
    return boost::json::value (std::string {text, length});
}

template <typename T>
    requires std::same_as<T, bool> || std::integral<T>
boost::json::value
to_value (T number, Style)
{
    return boost::json::value (number);
}

template <Described T>
boost::json::value
to_value (const T& what, Style style)
{
    return to_object (what, style);
}

template <typename T>
boost::json::value
to_value (const std::vector<T>& list, Style style)
{
    boost::json::array array;
    array.reserve (list.size ());
    for (const auto& one : list)
        array.push_back (to_value (one, style));
    return array;
}

template <typename T>
boost::json::value
to_value (const std::map<std::string, T>& map, Style style)
{
    boost::json::object object;
    for (const auto& [key, one] : map)
        object[key] = to_value (one, style);
    return object;
}

template <typename T>
bool
is_nothing (const T& value, Style style)
{
    if constexpr (std::same_as<T, std::string>)
        return value.empty ();
    else if constexpr (std::same_as<T, Moment>)
        return value.seconds == 0;
    else if constexpr (requires { value.has_value (); })
        return !value.has_value ();
    else if constexpr (requires { value.empty (); })
        return style == Style::Kept && value.empty ();
    else if constexpr (std::integral<T>)
        return style == Style::Kept && value == T {};
    else
        return false;
}

template <Described T>
boost::json::object
to_object (const T& what, Style style)
{
    static const T none {};
    boost::json::object object;
    auto put {[&] (const auto& one)
              {
                  const auto& value {what.*one.member};
                  /* What is zero is only left out if it is zero again when
                   * nothing is read. */
                  if (is_nothing (value, style) &&
                      (style == Style::Told ||
                       is_nothing (none.*one.member, style)))
                      return;
                  if constexpr (requires { value.has_value (); })
                  {
                      if (value)
                          object[one.name] = to_value (*value, style);
                  }
                  else
                      object[one.name] = to_value (value, style);
              }};
    std::apply ([&] (const auto&... one) { (put (one), ...); }, Fields<T>::list);
    return object;
}

/** As it is kept: always the same text for the same content. */
template <Described T>
std::string
to_kept (const T& what)
{
    return boost::json::serialize (to_object (what, Style::Kept));
}

/** As the API says it. */
template <Described T>
boost::json::object
to_told (const T& what)
{
    return to_object (what, Style::Told);
}

/* --- In --------------------------------------------------------------- */

/** Reads what is described, and remembers the first thing that is wrong.
 *  A strict reader is for requests: it refuses fields that there are not,
 *  and those that are only told. One that is not is for what we have
 *  written ourselves, perhaps with a later version of the program. */
class FieldReader
{
public:
    explicit FieldReader (bool strict) : m_strict {strict} {}

    const std::optional<Error>& error () const { return m_error; }

    void fail (const std::string& at, std::string message)
    {
        if (!m_error)
            m_error = Error {"request.invalid", std::move (message), at};
    }

    void read (const boost::json::value& from, std::string& into, size_t most,
               const std::string& at)
    {
        if (!from.is_string ())
            return fail (at, "A text is expected.");
        const auto& text {from.as_string ()};
        if (m_strict && text.size () > most)
            return fail (at, "The text is too long.");
        /* A line break is the only control character that a text has. */
        for (unsigned char c : text)
            if (m_strict && (c == 0x7f || (c < 0x20 && c != '\n')))
                return fail (at, "The text has a character that is no text.");
        into.assign (text.data (), text.size ());
    }

    template <typename T>
        requires std::same_as<T, bool>
    void read (const boost::json::value& from, T& into, size_t,
               const std::string& at)
    {
        if (!from.is_bool ())
            return fail (at, "true or false is expected.");
        into = from.as_bool ();
    }

    template <std::integral T>
        requires (!std::same_as<T, bool>)
    void read (const boost::json::value& from, T& into, size_t,
               const std::string& at)
    {
        if (!from.is_int64 () || !std::in_range<T> (from.as_int64 ()))
            return fail (at, "A whole number is expected.");
        into = static_cast<T> (from.as_int64 ());
    }

    void read (const boost::json::value& from, Moment& into, size_t,
               const std::string& at)
    {
        read (from, into.seconds, 0, at);
    }

    template <typename T>
    void read (const boost::json::value& from, std::optional<T>& into,
               size_t most, const std::string& at)
    {
        T value {};
        read (from, value, most, at);
        into = std::move (value);
    }

    template <typename T>
    void read (const boost::json::value& from, std::vector<T>& into, size_t most,
               const std::string& at)
    {
        if (!from.is_array ())
            return fail (at, "A list is expected.");
        const auto& array {from.as_array ()};
        if (m_strict && array.size () > most)
            return fail (at, "The list is too long.");
        into.clear ();
        into.reserve (array.size ());
        for (size_t i {0}; i < array.size () && !m_error; ++i)
        {
            T one {};
            read (array[i], one, 1000, at + "[" + std::to_string (i) + "]");
            into.push_back (std::move (one));
        }
    }

    template <typename T>
    void read (const boost::json::value& from, std::map<std::string, T>& into,
               size_t most, const std::string& at)
    {
        if (!from.is_object ())
            return fail (at, "A JSON object is expected.");
        if (m_strict && from.as_object ().size () > most)
            return fail (at, "There are too many fields.");
        into.clear ();
        for (const auto& [key, value] : from.as_object ())
        {
            T one {};
            read (value, one, 1000, below (at, std::string {key}));
            into.emplace (std::string {key}, std::move (one));
        }
    }

    template <Described T>
    void read (const boost::json::value& from, T& into, size_t,
               const std::string& at)
    {
        if (!from.is_object ())
            return fail (at, "A JSON object is expected.");
        const auto& object {from.as_object ()};
        size_t seen {0};
        auto take {[&] (const auto& one)
                   {
                       auto found {object.if_contains (one.name)};
                       if (!found || (m_strict && one.only_out))
                           return;
                       ++seen;
                       read (*found, into.*one.member, one.most,
                             below (at, one.name));
                   }};
        std::apply ([&] (const auto&... one) { (take (one), ...); },
                    Fields<T>::list);
        if (m_strict && !m_error && seen != object.size ())
            for (const auto& [key, value] : object)
                if (!is_field<T> (key))
                    return fail (below (at, std::string {key}),
                                 "There is no such field.");
    }

private:
    static std::string below (const std::string& at, const std::string& name)
    {
        return at.empty () ? name : at + "." + name;
    }

    template <typename T> static bool is_field (std::string_view name)
    {
        return std::apply (
            [&] (const auto&... one)
            { return ((!one.only_out && name == one.name) || ...); },
            Fields<T>::list);
    }

    bool m_strict;
    std::optional<Error> m_error;
};

/** What we have written ourselves; nothing if it is not that. */
template <Described T>
std::optional<T>
from_kept (const std::string& text)
{
    boost::system::error_code failure;
    auto value = boost::json::parse (text, failure);
    if (failure)
        return std::nullopt;
    T result {};
    FieldReader reader {false};
    reader.read (value, result, 0, "");
    if (reader.error ())
        return std::nullopt;
    return result;
}

/** The body of a request. */
template <Described T>
Result<T>
from_request (const std::string& body)
{
    boost::system::error_code failure;
    auto value = boost::json::parse (body, failure);
    if (failure)
        return std::unexpected (
            Error {"request.invalid", "The body is not JSON.", ""});
    T result {};
    FieldReader reader {true};
    reader.read (value, result, 0, "");
    if (reader.error ())
        return std::unexpected (*reader.error ());
    return result;
}

} // namespace gcse

#endif /* GCSE_JSON_FIELDS_HPP */
