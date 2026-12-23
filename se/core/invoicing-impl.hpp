// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing-impl.hpp
 *  @brief What the parts of the invoicing share. Inside the command layer
 *  only.
 */

#ifndef GCSE_INVOICING_IMPL_HPP
#define GCSE_INVOICING_IMPL_HPP

#include "books.hpp"
#include "invoice-fields.hpp"
#include "invoicing.hpp"
#include "number-format.hpp"
#include "vat.hpp"

#include <glib.h>
#include <glib/gi18n.h>

#include <gnc-commodity.h>
#include <gnc-date.h>
#include <gnc-se-records.hpp>

#include <chrono>
#include <map>
#include <optional>
#include <string>

namespace gcse
{

inline std::unexpected<Error>
refused (std::string code, std::string message, std::string field = "")
{
    return std::unexpected (
        Error {std::move (code), std::move (message), std::move (field)});
}

std::string trimmed (const std::string& text);
std::string folded_text (const std::string& text);
/** The first @a digits of the SHA-256 of a text. */
std::string checksum_of (const std::string& text, size_t digits = 64);
std::string in_language (const TextIn& texts, const std::string& language);

/** "12.5" with 4 decimals is 125000. Nothing if it is no number, or has
 *  more decimals than that. */
std::optional<int64_t> parse_scaled (const std::string& text, int decimals);
/** And back, with no more zeros at the end than to @a least decimals. */
std::string write_scaled (int64_t value, int decimals, int least);

inline std::string
id_text (const GncGUID* guid)
{
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

/** A translated text with other texts in it, for the processing history. */
template <typename... Texts>
std::string
said (const char* format, const Texts&... texts)
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
    auto made {g_strdup_printf (format, texts.c_str ()...)};
#pragma GCC diagnostic pop
    std::string result {made};
    g_free (made);
    return result;
}

/** Which file is the logotype; none if there is no name of a file. */
struct KeptLogo
{
    std::string sha256;
    int64_t size = 0;
    std::string kind;
};

template <> struct Fields<KeptLogo>
{
    static constexpr auto list = std::make_tuple (
        field ("sha256", &KeptLogo::sha256), field ("size", &KeptLogo::size),
        field ("kind", &KeptLogo::kind));
};

/** The kinds of records. They are in the storage for good. */
namespace kinds
{
inline constexpr const char* settings {"invoice-settings"};
inline constexpr const char* logo {"logo"};
inline constexpr const char* customer {"customer"};
inline constexpr const char* supplier {"supplier"};
inline constexpr const char* article {"article"};
inline constexpr const char* invoice {"invoice"};
} // namespace kinds

struct Invoicing::Impl
{
    explicit Impl (Books& of) : books {of} {}

    Books& books;
    InvoicingRules rules;

    /* The registers as they were read; brought up to date when something is
     * asked. */
    mutable std::map<std::string, Party> customers;
    mutable std::map<std::string, Party> suppliers;
    mutable std::map<std::string, Article> articles;

    const GncSeRecordStore& records () const;
    void refresh () const;
    template <typename T>
    static void take (std::map<std::string, T>& into, const GncSeRecord& record);
    /** The latest record of a kind that has one at a time. */
    const GncSeRecord* only (const char* kind) const;
    Result<void> keep_only (const char* kind, const std::string& body,
                            const std::string& event);

    InvoiceSettings settings () const;
    std::optional<KeptLogo> current_logo () const;
    std::map<std::string, Party>& register_of (PartyKind kind) const;
    Party told (Party party) const;

    /** The account that is used for something: the id, or empty. */
    std::string account_for (const std::string& key,
                             const InvoiceSettingsContent& chosen) const;
    std::optional<Error> wrong_account (const std::string& id,
                                        const std::string& field) const;
    std::optional<Error> wrong_currency (const std::string& code) const;
    static std::optional<Error> tidy (PaymentMeans& pay_to);
    static std::optional<Error> tidy (Address& address);
    static std::optional<Error> tidy_vat_number (std::string& number);

    Result<PartyContent> check (PartyKind kind, const PartyContent& content,
                                const std::string& id) const;
    Result<ArticleContent> check (const ArticleContent& content,
                                  const std::string& id) const;

    std::chrono::year_month_day today () const;
    numbering::About about (std::chrono::year_month_day date, bool credit,
                            const std::string& party) const;
};

} // namespace gcse

#endif /* GCSE_INVOICING_IMPL_HPP */
