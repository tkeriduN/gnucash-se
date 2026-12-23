// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file pdf.hpp
 *  @brief Making a PDF: Typst is run as a process of its own, on a
 *  template of the server and the data of one report. Nothing here knows
 *  of the engine or of HTTP. Design: docs/design/15-pdf-and-mail.md,
 *  sections 3 and 4.
 */

#ifndef GCSE_PDF_HPP
#define GCSE_PDF_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace gcse::pdf
{

/** The Typst that was found. */
struct Program
{
    std::string path;
    std::string version; ///< E.g. "0.15.1".
};

/** The oldest Typst that the templates are written for. */
inline constexpr const char* oldest_version = "0.15.0";

/** Find Typst and ask it which version it is: @a wanted, a path or a
 *  name to look for in PATH; "typst" if it is empty. An error text if it
 *  is not there, cannot be run or is older than the templates need. */
std::expected<Program, std::string> find_program (const std::string& wanted);

/** True if version @a have is @a least or later; both are numbers with
 *  dots between. */
bool version_at_least (const std::string& have, const std::string& least);

struct Settings
{
    std::string program;   ///< The path of Typst, as find_program() gave it.
    std::string templates; ///< The directory with the templates.
    std::string fonts;     ///< The directory with the fonts.
    /** A directory that the renderer makes, for itself alone, and
     *  removes when it ends. The directory above it has to be there. */
    std::string work;
    /** How long one PDF may take. */
    std::chrono::milliseconds longest {60'000};
    /** The address space of Typst, in bytes. */
    std::uint64_t memory = std::uint64_t {4} << 30;
    /** The largest PDF, in bytes: under what the gateway passes on from
     *  a book host (64 MiB). */
    std::uint64_t largest = std::uint64_t {60} << 20;
    /** The most lines of one report: entries of a ledger, vouchers and
     *  their lines. A line takes Typst 1 to 2 ms and about 95 kB of memory
     *  at the most, and 1 to 2 kB of the file (design 15, section 13). The
     *  renderer does not count them; the one who puts the report together
     *  asks the company for no more than this. */
    std::size_t lines = 10'000;
};

/** One PDF to make. */
struct Job
{
    /** The template, by its name without ".typ": letters and hyphens. */
    std::string report;
    /** What the template reads: one JSON value, as text. */
    std::string data;
    /** The time that the PDF says it was made, in seconds since 1970. */
    std::int64_t made = 0;
    /** A picture that the template can show, "png" or "jpg": its bytes, or
     *  empty. The template finds it as sys.inputs.picture. */
    std::string picture;
    std::string picture_kind;
};

enum class Trouble
{
    TooLong, ///< Typst was stopped at the time limit.
    Failed,  ///< Typst could not be run, or did not make the PDF.
};

struct Failure
{
    Trouble trouble;
    /** For the log of the server; never for the one who asked, since
     *  what Typst says can quote the data. */
    std::string detail;
};

/** JSON text with every character that cannot be set in a PDF for the
 *  archive replaced by U+FFFD: control characters other than tab and the
 *  ends of lines, U+FEFF, U+FFFE, what is left of a surrogate pair, and
 *  the private-use areas. A character that is written as an escape is
 *  seen as well. Typst refuses the whole report for one of them
 *  (design 15, section 4.2). render() does this to its data. */
std::string settable (std::string_view json);

/** Makes PDFs. render() may be called from several threads at once. */
class Renderer
{
public:
    /** Make the working directory and copy the templates to it. An error
     *  text if that cannot be done. */
    static std::expected<std::unique_ptr<Renderer>, std::string> make (
        Settings settings);
    ~Renderer ();
    Renderer (const Renderer&) = delete;
    Renderer& operator= (const Renderer&) = delete;

    /** The PDF, as its bytes. Blocks for as long as Typst takes. */
    std::expected<std::string, Failure> render (const Job& job) const;

    /** True if there is a template of that name. */
    bool has_template (const std::string& report) const;

private:
    struct Impl;
    explicit Renderer (std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

} // namespace gcse::pdf

#endif /* GCSE_PDF_HPP */
