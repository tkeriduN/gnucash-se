// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/** @file system-documentation-fields.hpp
 *  @brief How the versions of the system documentation and the company's
 *  own words in it are written as JSON: as they are told, and as they are
 *  kept.
 *
 *  Design: docs/design/25-system-documentation.md.
 */

#ifndef GCSE_SYSTEM_DOCUMENTATION_FIELDS_HPP
#define GCSE_SYSTEM_DOCUMENTATION_FIELDS_HPP

#include "json-fields.hpp"

namespace gcse
{

/** The body of a version: a sealed record. The document is kept as the
 *  text that it was given as, so that what is read later is what was
 *  kept. */
struct KeptSystemDocumentation
{
    std::string fingerprint;
    std::string rules;
    std::string program;
    std::string reason;
    std::string content;
};

template <> struct Fields<KeptSystemDocumentation>
{
    using T = KeptSystemDocumentation;
    static constexpr auto list = std::make_tuple (
        field ("fingerprint", &T::fingerprint, 64), field ("rules", &T::rules, 40),
        field ("program", &T::program, 80), field ("reason", &T::reason, 20),
        field ("content", &T::content, Company::largest_system_documentation));
};

template <> struct Fields<SystemDocumentationVersion>
{
    using T = SystemDocumentationVersion;
    static constexpr auto list = std::make_tuple (
        told ("number", &T::number), told ("kept_at", &T::kept_at),
        told ("kept_by", &T::kept_by), told ("reason", &T::reason),
        told ("fingerprint", &T::fingerprint), told ("rules", &T::rules),
        told ("program", &T::program), told ("size", &T::size));
};

/** What names the document that is to be kept: the fingerprint that it had
 *  when it was looked at. */
struct SystemDocumentationAsked
{
    std::string fingerprint;
};

template <> struct Fields<SystemDocumentationAsked>
{
    using T = SystemDocumentationAsked;
    static constexpr auto list =
        std::make_tuple (field ("fingerprint", &T::fingerprint, 64));
};

/** In bytes: 4 000 characters, each of which may take four. */
inline constexpr size_t most_of_a_note {16'000};

template <> struct Fields<SystemDocumentationNotes>
{
    using T = SystemDocumentationNotes;
    static constexpr auto list = std::make_tuple (
        field ("bookkeeping", &T::bookkeeping, most_of_a_note),
        field ("archive", &T::archive, most_of_a_note),
        field ("other_systems", &T::other_systems, most_of_a_note),
        field ("other", &T::other, most_of_a_note), told ("etag", &T::etag));
};

} // namespace gcse

#endif /* GCSE_SYSTEM_DOCUMENTATION_FIELDS_HPP */
