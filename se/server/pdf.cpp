// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

#include "pdf.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

#include "process.hpp"
#include "secret.hpp"

namespace gcse::pdf
{

namespace
{

namespace fs = std::filesystem;

/* The standards that every PDF is to meet: PDF/A-2a, for keeping, and
 * PDF/UA-1, for reading with assistive technology. Typst refuses to
 * write a file that does not meet them. */
constexpr const char* standards = "a-2a,ua-1";

/* What is kept of what Typst said, for the log. */
constexpr size_t most_said = 2000;

std::vector<int>
numbers_of (const std::string& version)
{
    std::vector<int> numbers;
    int number = 0;
    bool any = false;
    for (char character : version)
    {
        if (character >= '0' && character <= '9')
        {
            number = number > 100000 ? number : number * 10 + (character - '0');
            any = true;
        }
        else if (character == '.' && any)
        {
            numbers.push_back (number);
            number = 0;
            any = false;
        }
        else
            break;
    }
    if (any)
        numbers.push_back (number);
    return numbers;
}

bool
is_template_name (const std::string& name)
{
    if (name.empty () || name.size () > 40)
        return false;
    for (char character : name)
        if (!((character >= 'a' && character <= 'z') || character == '-'))
            return false;
    return true;
}

std::string
first_of (const std::string& text)
{
    auto said {text.substr (0, most_said)};
    while (!said.empty () && (said.back () == '\n' || said.back () == ' '))
        said.pop_back ();
    return said;
}

/* Removes the files of a job when the job is over, however it went. */
struct Files
{
    std::vector<std::string> paths;
    ~Files ()
    {
        for (const auto& path : paths)
            ::unlink (path.c_str ());
    }
};

} // namespace

bool
version_at_least (const std::string& have, const std::string& least)
{
    auto has {numbers_of (have)};
    auto needs {numbers_of (least)};
    if (has.empty ())
        return false;
    for (size_t index = 0; index < needs.size (); ++index)
    {
        auto here {index < has.size () ? has[index] : 0};
        if (here != needs[index])
            return here > needs[index];
    }
    return true;
}

std::expected<Program, std::string>
find_program (const std::string& wanted)
{
    Program program;
    program.path = gcse::find_program (wanted.empty () ? "typst" : wanted);
    if (program.path.find ('/') == std::string::npos)
        return std::unexpected ("Typst was not found (" + program.path +
                                " is not in PATH).");
    Spawn spawn;
    spawn.program = program.path;
    spawn.arguments = {"--version"};
    auto said {run (spawn, std::chrono::seconds {10})};
    if (!said)
        return std::unexpected ("Typst could not be run: " + said.error ());
    /* "typst 0.15.1 (ab12cd34)" */
    std::istringstream words {said->out};
    std::string name;
    words >> name >> program.version;
    if (said->ended.code != 0 || name != "typst" ||
        numbers_of (program.version).empty ())
        return std::unexpected (program.path + " did not say which version of "
                                               "Typst it is.");
    if (!version_at_least (program.version, oldest_version))
        return std::unexpected ("Typst " + program.version + " at " +
                                program.path + " is older than " +
                                oldest_version + ", which the templates need.");
    return program;
}

struct Renderer::Impl
{
    Settings settings;
    std::atomic<std::uint64_t> next {1};
};

Renderer::Renderer (std::unique_ptr<Impl> impl) : m_impl {std::move (impl)} {}

namespace
{

/* True for a character that Typst will not put in a PDF/A, or that no
 * typeface draws. */
bool
unsettable (char32_t character)
{
    if (character < 0x20)
        return character != '\t' && character != '\n' && character != '\r';
    return (character >= 0x7f && character <= 0x9f) ||
           (character >= 0xd800 && character <= 0xdfff) ||
           character == 0xfeff || character == 0xfffe ||
           (character >= 0xe000 && character <= 0xf8ff) ||
           (character >= 0xf0000 && character <= 0xffffd) ||
           (character >= 0x100000 && character <= 0x10fffd);
}

/* The four hexadecimal digits of an escape, from "\\u" at @a at; -1 if
 * they are not there. */
long
escaped (std::string_view text, size_t at)
{
    if (at + 6 > text.size () || text[at] != '\\' || text[at + 1] != 'u')
        return -1;
    long value = 0;
    for (size_t index = at + 2; index < at + 6; ++index)
    {
        char digit {text[index]};
        value <<= 4;
        if (digit >= '0' && digit <= '9')
            value += digit - '0';
        else if (digit >= 'a' && digit <= 'f')
            value += digit - 'a' + 10;
        else if (digit >= 'A' && digit <= 'F')
            value += digit - 'A' + 10;
        else
            return -1;
    }
    return value;
}

} // namespace

std::string
settable (std::string_view json)
{
    static constexpr std::string_view replacement {"\xef\xbf\xbd"};
    static constexpr std::string_view escaped_replacement {"\\ufffd"};
    std::string result;
    result.reserve (json.size ());
    size_t at = 0;
    while (at < json.size ())
    {
        auto byte {static_cast<unsigned char> (json[at])};
        if (byte == '\\' && at + 1 < json.size ())
        {
            /* An escape. Outside a string there is no backslash, so this
             * is in one. */
            char kind {json[at + 1]};
            if (kind == 'b' || kind == 'f')
            {
                result += escaped_replacement;
                at += 2;
                continue;
            }
            auto first {kind == 'u' ? escaped (json, at) : -1};
            if (first < 0)
            {
                result.append (json, at, 2);
                at += 2;
                continue;
            }
            size_t length = 6;
            char32_t character {static_cast<char32_t> (first)};
            if (first >= 0xd800 && first <= 0xdbff)
            {
                auto second {escaped (json, at + 6)};
                if (second >= 0xdc00 && second <= 0xdfff)
                {
                    character = 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
                    length = 12;
                }
            }
            if (unsettable (character))
                result += escaped_replacement;
            else
                result.append (json, at, length);
            at += length;
            continue;
        }
        if (byte < 0x80)
        {
            result += json[at++];
            continue;
        }
        /* A character of several bytes. What is not UTF-8 is left as it
         * is, for Typst to refuse. */
        size_t length {byte >= 0xf0 ? 4u : byte >= 0xe0 ? 3u : byte >= 0xc0 ? 2u : 1u};
        char32_t character {length == 4   ? byte & 0x07u
                            : length == 3 ? byte & 0x0fu
                            : length == 2 ? byte & 0x1fu
                                          : 0u};
        bool whole {length > 1 && at + length <= json.size ()};
        for (size_t index = 1; whole && index < length; ++index)
        {
            auto next {static_cast<unsigned char> (json[at + index])};
            whole = (next & 0xc0) == 0x80;
            character = (character << 6) | (next & 0x3fu);
        }
        if (!whole)
        {
            result += json[at++];
            continue;
        }
        if (unsettable (character))
            result += replacement;
        else
            result.append (json, at, length);
        at += length;
    }
    return result;
}

Renderer::~Renderer ()
{
    std::error_code ignored;
    fs::remove_all (m_impl->settings.work, ignored);
}

std::expected<std::unique_ptr<Renderer>, std::string>
Renderer::make (Settings settings)
{
    std::error_code error;
    /* What is left of a host that did not end in order is not kept: the
     * directory is this host's alone, by its name. */
    fs::remove_all (settings.work, error);
    if (::mkdir (settings.work.c_str (), 0700) != 0)
        return std::unexpected (settings.work + ": " + std::strerror (errno));
    /* Said again: a directory can have rules of its own for what is made
     * in it, which go before the mode that was asked for. */
    ::chmod (settings.work.c_str (), 0700);

    size_t templates = 0;
    for (const auto& entry : fs::directory_iterator {settings.templates, error})
    {
        auto extension {entry.path ().extension ().string ()};
        if (!entry.is_regular_file () || (extension != ".typ" && extension != ".json"))
            continue;
        auto copy {fs::path {settings.work} / entry.path ().filename ()};
        std::error_code failed;
        fs::copy_file (entry.path (), copy, failed);
        if (failed)
        {
            fs::remove_all (settings.work, error);
            return std::unexpected (entry.path ().string () + ": " +
                                    failed.message ());
        }
        ::chmod (copy.c_str (), 0600);
        if (extension == ".typ")
            ++templates;
    }
    if (error || templates == 0)
    {
        std::error_code ignored;
        fs::remove_all (settings.work, ignored);
        return std::unexpected ("No templates in " + settings.templates + ".");
    }
    auto impl {std::make_unique<Impl> ()};
    impl->settings = std::move (settings);
    return std::unique_ptr<Renderer> {new Renderer {std::move (impl)}};
}

bool
Renderer::has_template (const std::string& report) const
{
    if (!is_template_name (report))
        return false;
    std::error_code error;
    return fs::is_regular_file (
        fs::path {m_impl->settings.work} / (report + ".typ"), error);
}

std::expected<std::string, Failure>
Renderer::render (const Job& job) const
{
    const auto& settings {m_impl->settings};
    if (!has_template (job.report))
        return std::unexpected (
            Failure {Trouble::Failed, "No template named " + job.report + "."});

    auto number {std::to_string (m_impl->next.fetch_add (1))};
    auto data_name {"job-" + number + ".json"};
    auto data_path {settings.work + "/" + data_name};
    auto pdf_path {settings.work + "/job-" + number + ".pdf"};
    auto picture_name {"job-" + number + "." + job.picture_kind};
    auto picture_path {settings.work + "/" + picture_name};
    bool picture {job.picture_kind == "png" || job.picture_kind == "jpg"};
    Files files {{data_path, pdf_path, picture_path}};
    if (picture && !http::write_private (picture_path, job.picture))
        return std::unexpected (
            Failure {Trouble::Failed, picture_path + " could not be written."});
    if (!http::write_private (data_path, settable (job.data)))
        return std::unexpected (
            Failure {Trouble::Failed, data_path + " could not be written."});

    Spawn spawn;
    spawn.program = settings.program;
    spawn.arguments = {"compile",
                       "--root", settings.work,
                       "--font-path", settings.fonts,
                       "--ignore-system-fonts",
                       /* No package is used; if a template ever asked for
                        * one, it is looked for here and nowhere else. */
                       "--package-path", settings.work,
                       "--package-cache-path", settings.work,
                       "--pdf-standard", standards,
                       "--creation-timestamp", std::to_string (job.made),
                       "--input", "data=" + data_name,
                       "--diagnostic-format", "short"};
    if (picture)
        for (const auto& argument : {std::string {"--input"},
                                     "picture=" + picture_name})
            spawn.arguments.push_back (argument);
    spawn.arguments.push_back (settings.work + "/" + job.report + ".typ");
    spawn.arguments.push_back (pdf_path);
    /* Nothing of this process's environment: Typst needs none of it. */
    spawn.environment = {};
    spawn.directory = settings.work;
    spawn.limits.memory = settings.memory;
    spawn.limits.file_size = settings.largest;
    spawn.limits.low_priority = true;

    auto finished {run_to_end (spawn, settings.longest)};
    if (!finished)
        return std::unexpected (Failure {Trouble::Failed, finished.error ()});
    if (finished->stopped)
        return std::unexpected (
            Failure {Trouble::TooLong, "Typst was stopped at the time limit."});
    if (finished->ended.code != 0)
    {
        auto how {finished->ended.signal != 0
                      ? "signal " + std::to_string (finished->ended.signal)
                      : "code " + std::to_string (finished->ended.code)};
        return std::unexpected (Failure {
            Trouble::Failed,
            "Typst ended with " + how + ": " + first_of (finished->err)});
    }

    std::ifstream file {pdf_path, std::ios::binary};
    std::string pdf {std::istreambuf_iterator<char> {file},
                     std::istreambuf_iterator<char> {}};
    if (!file.good () && !file.eof ())
        pdf.clear ();
    if (pdf.rfind ("%PDF-", 0) != 0)
        return std::unexpected (
            Failure {Trouble::Failed, "Typst made no PDF: " +
                                          first_of (finished->err)});
    return pdf;
}

} // namespace gcse::pdf
