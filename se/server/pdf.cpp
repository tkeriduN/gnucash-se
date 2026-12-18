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
    Files files {{data_path, pdf_path}};
    if (!http::write_private (data_path, job.data))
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
                       "--diagnostic-format", "short",
                       settings.work + "/" + job.report + ".typ",
                       pdf_path};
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
