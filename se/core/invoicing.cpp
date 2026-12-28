// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** @file invoicing.cpp
 *  @brief The settings of the invoicing, and the registers of customers,
 *  suppliers and articles. Design: docs/design/16-invoices.md.
 */

#include <config.h>

#include "invoicing-impl.hpp"

#include "number-format.hpp"
#include "payment-reference.hpp"

#include <gnc-se.hpp>

#include <algorithm>
#include <array>
#include <charconv>

namespace gcse
{

/* --- Small things ----------------------------------------------------- */

std::string
trimmed (const std::string& text)
{
    auto first {text.find_first_not_of (" \t\n")};
    if (first == std::string::npos)
        return "";
    return text.substr (first, text.find_last_not_of (" \t\n") - first + 1);
}

std::string
folded_text (const std::string& text)
{
    auto fold {g_utf8_casefold (text.c_str (), -1)};
    std::string result {fold};
    g_free (fold);
    return result;
}

std::string
checksum_of (const std::string& text, size_t digits)
{
    auto hex {g_compute_checksum_for_data (
        G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (text.data ()),
        text.size ())};
    std::string result {hex};
    g_free (hex);
    return result.substr (0, digits);
}

std::string
in_language (const TextIn& texts, const std::string& language)
{
    auto found {texts.find (language)};
    if (found == texts.end ())
        found = texts.begin ();
    return found == texts.end () ? "" : found->second;
}

std::optional<int64_t>
parse_scaled (const std::string& text, int decimals)
{
    size_t pos {0};
    bool negative {false};
    if (!text.empty () && (text[0] == '-' || text[0] == '+'))
        negative = text[pos++] == '-';
    /* What is read can be written and read again, and multiplied by a rate. */
    constexpr int64_t most {10'000'000'000'000'000};
    int64_t value {0};
    int digits {0}, after {-1};
    for (; pos < text.size (); ++pos)
    {
        char c {text[pos]};
        if (c == '.' && after < 0)
        {
            after = 0;
            continue;
        }
        if (c < '0' || c > '9' || ++digits > 24)
            return std::nullopt;
        if (after >= 0 && ++after > decimals)
        {
            /* Zeros after the last decimal say nothing. */
            if (c != '0')
                return std::nullopt;
            continue;
        }
        value = value * 10 + (c - '0');
        if (value >= most)
            return std::nullopt;
    }
    if (digits == 0)
        return std::nullopt;
    for (int i {std::clamp (after, 0, decimals)}; i < decimals; ++i)
        if (value *= 10; value >= most)
            return std::nullopt;
    return negative ? -value : value;
}

std::string
write_scaled (int64_t value, int decimals, int least)
{
    auto digits {std::to_string (value < 0 ? -value : value)};
    auto width {static_cast<size_t> (decimals) + 1};
    if (digits.size () < width)
        digits.insert (0, width - digits.size (), '0');
    auto whole {digits.size () - static_cast<size_t> (decimals)};
    auto part {digits.substr (whole)};
    while (part.size () > static_cast<size_t> (least) && part.back () == '0')
        part.pop_back ();
    return (value < 0 ? "-" : "") + digits.substr (0, whole) +
        (part.empty () ? "" : "." + part);
}

std::optional<ImageSize>
image_size (std::string_view bytes)
{
    auto at {[&] (size_t i) { return static_cast<unsigned char> (bytes[i]); }};
    auto two {[&] (size_t i) { return at (i) << 8 | at (i + 1); }};
    if (bytes.starts_with ("\x89PNG\r\n\x1a\n"))
    {
        if (bytes.size () < 33 || bytes.substr (12, 4) != "IHDR" ||
            two (16) != 0 || two (20) != 0)
            return std::nullopt;
        return ImageSize {two (18), two (22)};
    }
    if (!bytes.starts_with ("\xff\xd8\xff"))
        return std::nullopt;
    /* From one part of the file to the next until the one with the size. */
    for (size_t i {2}; i + 9 < bytes.size ();)
    {
        if (at (i) != 0xff)
            return std::nullopt;
        auto kind {at (i + 1)};
        if (kind == 0xff)
        {
            ++i;
            continue;
        }
        if (kind >= 0xc0 && kind <= 0xcf && kind != 0xc4 && kind != 0xc8 &&
            kind != 0xcc)
            return ImageSize {two (i + 7), two (i + 5)};
        i += 2 + static_cast<size_t> (two (i + 2));
    }
    return std::nullopt;
}

/* --- Rules ------------------------------------------------------------ */

const InvoicingRules::Account*
InvoicingRules::account (const std::string& key) const
{
    auto found {std::find_if (accounts.begin (), accounts.end (),
                              [&] (const Account& one) { return one.key == key; })};
    return found == accounts.end () ? nullptr : &*found;
}

const InvoicingRules::Sale*
InvoicingRules::sale (const std::string& code) const
{
    auto found {std::find_if (sales.begin (), sales.end (),
                              [&] (const Sale& one) { return one.code == code; })};
    return found == sales.end () ? nullptr : &*found;
}

const InvoicingRules::Purchase*
InvoicingRules::purchase (const std::string& code) const
{
    auto found {std::find_if (purchases.begin (), purchases.end (),
                              [&] (const Purchase& one) { return one.code == code; })};
    return found == purchases.end () ? nullptr : &*found;
}

const HouseWorkRules::Work*
HouseWorkRules::work (const std::string& code) const
{
    auto found {std::find_if (works.begin (), works.end (),
                              [&] (const Work& one) { return one.code == code; })};
    return found == works.end () ? nullptr : &*found;
}

const HouseWorkRules::Rate*
HouseWorkRules::rate (const std::string& date) const
{
    const Rate* holds {nullptr};
    for (const auto& one : rates)
        if (one.from <= date)
            holds = &one;
    return holds;
}

/* --- What is remembered ----------------------------------------------- */

Invoicing::Invoicing (Books& books) : m {std::make_unique<Impl> (books)} {}
Invoicing::~Invoicing () = default;

const GncSeRecordStore&
Invoicing::Impl::records () const
{
    return gnc_se_book_get_records (books.engine_book ());
}

template <typename T>
void
Invoicing::Impl::take (std::map<std::string, T>& into, const GncSeRecord& record)
{
    auto read {from_kept<T> (record.body)};
    if (!read)
    {
        g_warning ("A record of the invoicing, %s, cannot be read.",
                   record.id.c_str ());
        read.emplace ();
    }
    read->id = record.id;
    read->etag = checksum_of (record.id + record.body, 20);
    into[record.id] = std::move (*read);
}

void
Invoicing::Impl::refresh () const
{
    auto changed {gnc_se_take_changed_records (books.engine_book ())};
    bool all {changed.all};
    if (changed.all)
    {
        customers.clear ();
        suppliers.clear ();
        articles.clear ();
        invoices = {};
        changed.ids.clear ();
        for (const auto& [id, record] : records ().records ())
            changed.ids.push_back (id);
    }
    for (const auto& id : changed.ids)
    {
        customers.erase (id);
        suppliers.erase (id);
        articles.erase (id);
        invoices.forget (id);
        invoices.forget_payment (id);
        invoices.forget_happened (id);
        invoices.forget_claim (id);
        invoices.forget_closing (id);
        auto record {records ().record (id)};
        if (!record)
            continue;
        if (record->kind == kinds::customer)
            take (customers, *record);
        else if (record->kind == kinds::supplier)
            take (suppliers, *record);
        else if (record->kind == kinds::article)
            take (articles, *record);
        else if (record->kind == kinds::invoice)
            invoices.take (*record);
        else if (record->kind == kinds::supplier_invoice)
            invoices.take_bill (*record);
        else if (record->kind == kinds::invoice_file)
            invoices.take_file (*record);
        else if (record->kind == kinds::settlement)
            invoices.take_payment (*record);
        else if (record->kind == kinds::delivery || record->kind == kinds::reminder)
            invoices.take_happened (*record);
        else if (record->kind == kinds::claim)
            invoices.take_claim (*record);
        else if (record->kind == kinds::cash_closing)
            invoices.take_closing (*record);
    }
    if (listener && (all || !changed.ids.empty ()))
        listener (all, changed.ids);
    /* As for the registers of the books (gcse-core.cpp): in the tests what
     * is remembered is held against what is stored, every time. */
    if (g_getenv ("GCSE_CHECK_REGISTERS"))
    {
        Held_invoices fresh;
        for (auto record : records ().of_kind (kinds::invoice))
            fresh.take (*record);
        for (auto record : records ().of_kind (kinds::supplier_invoice))
            fresh.take_bill (*record);
        for (auto record : records ().of_kind (kinds::invoice_file))
            fresh.take_file (*record);
        for (auto record : records ().of_kind (kinds::settlement))
            fresh.take_payment (*record);
        for (auto kind : {kinds::delivery, kinds::reminder})
            for (auto record : records ().of_kind (kind))
                fresh.take_happened (*record);
        for (auto record : records ().of_kind (kinds::claim))
            fresh.take_claim (*record);
        for (auto record : records ().of_kind (kinds::cash_closing))
            fresh.take_closing (*record);
        if (!(fresh == invoices))
            g_error ("The invoices that are remembered are not those that are "
                     "stored.");
    }
}

const GncSeRecord*
Invoicing::Impl::only (const char* kind) const
{
    auto all {records ().of_kind (kind)};
    return all.empty () ? nullptr : all.back ();
}

InvoiceSettings
Invoicing::Impl::settings () const
{
    InvoiceSettings result;
    std::string body;
    if (auto kept {only (kinds::settings)})
    {
        body = kept->body;
        if (auto read {from_kept<InvoiceSettingsContent> (body)})
            static_cast<InvoiceSettingsContent&> (result) = *read;
    }
    /* The language of the company, until another one is chosen. */
    else if (auto language {gnc_se_book_get_setting (books.engine_book (),
                                                     "language")};
             !language.empty ())
        result.language = language;
    if (auto logo {current_logo ()})
        result.logo = logo->sha256;
    result.numbers_begun = records ().last_number (kinds::invoice) != 0;
    if (!result.pay_to.plusgiro.empty ())
        if (auto giro {reference::plusgiro (result.pay_to.plusgiro)};
            giro && !giro->checks)
            result.remarks.push_back ("plusgiro.check-digit");
    result.etag = checksum_of (body + "|" + result.logo, 20);
    return result;
}

std::optional<KeptLogo>
Invoicing::Impl::current_logo () const
{
    auto kept {only (kinds::logo)};
    auto read {kept ? from_kept<KeptLogo> (kept->body) : std::nullopt};
    return read && !read->sha256.empty () ? read : std::nullopt;
}

std::string
Invoicing::Impl::account_for (const std::string& key,
                              const InvoiceSettingsContent& chosen) const
{
    if (auto found {chosen.accounts.find (key)}; found != chosen.accounts.end ())
        return found->second;
    auto rule {rules ().account (key)};
    auto account {rule ? books.account_with_number (rule->number) : nullptr};
    return account ? id_text (xaccAccountGetGUID (account)) : "";
}

std::optional<Error>
Invoicing::Impl::wrong_account (const std::string& id,
                                const std::string& field) const
{
    auto account {books.account_with_id (id)};
    if (!account)
        return Error {"account.not-found", "There is no such account.", field};
    if (xaccAccountGetPlaceholder (account))
        return Error {"voucher.heading-account",
                      "The account is a heading and takes no vouchers.", field};
    return std::nullopt;
}

/* Written in one way, or refused. */
std::optional<Error>
Invoicing::Impl::tidy (PaymentMeans& pay_to)
{
    if (!pay_to.bankgiro.empty ())
    {
        auto giro {reference::bankgiro (pay_to.bankgiro)};
        if (!giro)
            return Error {"payment.bankgiro-invalid",
                          "It is not a bankgiro number.", "pay_to.bankgiro"};
        pay_to.bankgiro = *giro;
    }
    if (!pay_to.plusgiro.empty ())
    {
        auto giro {reference::plusgiro (pay_to.plusgiro)};
        if (!giro)
            return Error {"payment.plusgiro-invalid",
                          "It is not a plusgiro number.", "pay_to.plusgiro"};
        pay_to.plusgiro = giro->number;
    }
    if (!pay_to.iban.empty ())
    {
        auto iban {reference::iban (pay_to.iban)};
        if (!iban)
            return Error {"payment.iban-invalid", "It is not an IBAN.",
                          "pay_to.iban"};
        pay_to.iban = *iban;
    }
    if (!pay_to.bic.empty ())
    {
        auto bic {reference::bic (pay_to.bic)};
        if (!bic)
            return Error {"payment.bic-invalid", "It is not a BIC.",
                          "pay_to.bic"};
        pay_to.bic = *bic;
    }
    return std::nullopt;
}

std::optional<Error>
Invoicing::Impl::tidy (Address& address)
{
    for (auto text : {&address.street, &address.postal_code, &address.city})
        *text = trimmed (*text);
    if (address.country.empty ())
        return std::nullopt;
    auto country {reference::country (address.country)};
    if (!country)
        return Error {"address.country-invalid",
                      "A country is written with its two letters.",
                      "address.country"};
    /* Sweden is what it is when nothing is said. */
    address.country = *country == "SE" ? "" : *country;
    return std::nullopt;
}

std::optional<Error>
Invoicing::Impl::tidy_vat_number (std::string& number)
{
    number = trimmed (number);
    if (number.empty ())
        return std::nullopt;
    auto right {reference::vat_number (number)};
    if (!right)
        return Error {"vat-number.invalid", "It is not a VAT number.",
                      "vat_number"};
    number = *right;
    return std::nullopt;
}

namespace
{

/* What stands before and after an @ is for the mail server to know. */
bool
is_email (const std::string& text)
{
    auto at {text.find ('@')};
    return at != std::string::npos && at > 0 && at + 1 < text.size () &&
        text.find ('@', at + 1) == std::string::npos &&
        text.find_first_of (" \n<>,;") == std::string::npos;
}

std::optional<Error>
tidy_email (std::string& email)
{
    email = trimmed (email);
    if (email.empty () || is_email (email))
        return std::nullopt;
    return Error {"email.invalid", "It is not an e-mail address.", "email"};
}

} // namespace

bool
is_language (const std::string& language)
{
    return language == "sv" || language == "en";
}

std::optional<Error>
wrong_days (int days)
{
    if (days >= 0 && days <= 365)
        return std::nullopt;
    return Error {"payment-days.invalid", "From 0 to 365 days are expected.",
                  "payment_days"};
}

std::string
one_line (std::string text)
{
    std::replace (text.begin (), text.end (), '\n', ' ');
    return trimmed (text);
}

/* --- Rules and settings ----------------------------------------------- */

void
Invoicing::set_rules (InvoicingRules rules)
{
    m->rules_for_all = std::move (rules);
}

void
Invoicing::set_rules_of_charts (std::map<std::string, InvoicingRules> rules)
{
    m->rules_by_id = std::move (rules);
}

const InvoicingRules&
Invoicing::rules () const
{
    return m->rules ();
}

const InvoicingRules&
Invoicing::Impl::rules () const
{
    if (!rules_by_id.empty ())
        if (auto found {rules_by_id.find (books.invoicing_rules ())};
            found != rules_by_id.end ())
            return found->second;
    return rules_for_all;
}

Result<InvoicingRulesTold>
Invoicing::rules_told (const std::string& language) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    auto settings {m->settings ()};
    InvoicingRulesTold told;
    for (const auto& one : m->rules ().accounts)
        told.accounts.push_back ({one.key, in_language (one.title, language),
                                  one.number, m->account_for (one.key, settings),
                                  settings.accounts.contains (one.key),
                                  one.optional});
    for (const auto& one : m->rules ().sales)
        told.sales.push_back ({one.code, in_language (one.title, language),
                               one.rate, one.taxed, one.kind,
                               in_language (one.note, language), one.buyer_vat});
    for (const auto& one : m->rules ().purchases)
    {
        auto bought {m->books.account_with_id (m->account_for (one.bought, settings))};
        told.purchases.push_back ({one.code, in_language (one.title, language),
                                   one.rate, !one.owed.empty (), one.taxed,
                                   bought ? xaccAccountGetCode (bought) : ""});
    }
    told.reference_rates = m->reference_rates (settings);
    told.house_work_rates = m->rules ().house_work.rates;
    for (const auto& one : m->rules ().house_work.works)
        told.house_works.push_back ({one.code, one.kind,
                                     in_language (one.title, language), one.flat});
    return told;
}

Result<InvoiceSettings>
Invoicing::settings () const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    return m->settings ();
}

Result<InvoiceSettings>
Invoicing::update_settings (const InvoiceSettingsContent& content,
                            const std::string& etag)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    auto before {m->settings ()};
    if (before.etag != etag)
        return refused ("conflict", "The settings have been changed by someone "
                                    "else.");
    auto book {m->books.engine_book ()};
    auto wanted {content};
    for (auto text : {&wanted.seat, &wanted.phone, &wanted.website, &wanted.text})
        *text = trimmed (*text);
    for (auto wrong : {Impl::tidy (wanted.address), Impl::tidy (wanted.pay_to),
                       Impl::tidy_vat_number (wanted.vat_number),
                       tidy_email (wanted.email), wrong_days (wanted.payment_days)})
        if (wrong)
            return std::unexpected (*wrong);
    if (!is_language (wanted.language))
        return refused ("language.invalid", "sv or en is expected.", "language");
    if (wanted.late_interest != "law" && wanted.late_interest != "agreed" &&
        wanted.late_interest != "none")
        return refused ("request.invalid", "law, agreed or none is expected.",
                        "late_interest");
    for (auto wrong : {tidy_number (wanted.late_interest_rate, 2, 0,
                                    "late_interest_rate"),
                       tidy_number (wanted.reminder_fee, 2, 2, "reminder_fee"),
                       Impl::tidy (wanted.reference_rates)})
        if (wrong)
            return std::unexpected (*wrong);
    if (auto rate {from_money (wanted.late_interest_rate)};
        wanted.late_interest == "agreed" ? rate <= 0 || rate > 100'00
                                         : !wanted.late_interest_rate.empty ())
        return refused ("late-interest.rate-invalid",
                        "The rate that was agreed is more than 0 and at most 100 "
                        "percent, and is there when one was agreed.",
                        "late_interest_rate");
    if (auto fee {from_money (wanted.reminder_fee)}; fee < 0 || fee > highest_fee)
        return refused ("reminder.fee-too-high", "The law sets the fee for a reminder "
                                                 "to at most 60 kronor.",
                        "reminder_fee");
    if (wanted.reminder_fee == "0.00")
        wanted.reminder_fee.clear ();
    if (wanted.reminder_days < 1 || wanted.reminder_days > 365)
        return refused ("payment-days.invalid", "From 1 to 365 days are expected.",
                        "reminder_days");
    auto series {gnc_se_book_get_series (book)};
    for (auto [name, code] :
         {std::pair {"invoice_series", &wanted.invoice_series},
          std::pair {"payment_series", &wanted.payment_series},
          std::pair {"supplier_invoice_series", &wanted.supplier_invoice_series}})
        if (!code->empty () && *code != gnc_se_book_get_default_series (book) &&
            std::none_of (series.begin (), series.end (),
                          [&] (const GncSeSeries& one) { return one.code == *code; }))
            return refused ("voucher.unknown-series",
                            "The company has no such voucher series.", name);
    for (auto [name, numbers, use] :
         {std::tuple {"invoice_numbers", &wanted.invoice_numbers,
                      numbering::Use::Invoice},
          std::tuple {"customer_numbers", &wanted.customer_numbers,
                      numbering::Use::Register},
          std::tuple {"supplier_numbers", &wanted.supplier_numbers,
                      numbering::Use::Register},
          std::tuple {"article_numbers", &wanted.article_numbers,
                      numbering::Use::Register}})
    {
        if (auto read {numbering::Format::read (numbers->format, use)}; !read)
            return refused (read.error (), "The format of the numbers is wrong.",
                            std::string {name} + ".format");
        if (numbers->first < 1 || numbers->first > 999'999'999)
            return refused ("number-format.first-invalid",
                            "The first number is from 1 to 999999999.",
                            std::string {name} + ".first");
    }
    if (wanted.invoice_numbers.first != before.invoice_numbers.first &&
        before.numbers_begun)
        return refused ("number-format.begun",
                        "An invoice has a number already.",
                        "invoice_numbers.first");
    for (const auto& [key, id] : wanted.accounts)
    {
        if (!m->rules ().account (key))
            return refused ("request.invalid", "There is no such use of an "
                                               "account.", "accounts." + key);
        if (auto wrong {m->wrong_account (id, "accounts." + key)})
            return std::unexpected (*wrong);
    }
    m->refresh ();
    if (auto wrong {m->wrong_methods (wanted.methods, before.methods)})
        return std::unexpected (*wrong);

    auto done {m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_begin_numbers (book, kinds::invoice,
                                          wanted.invoice_numbers.first) &&
            !before.numbers_begun)
            return refused ("invoicing.failed", "The numbers were not chosen.");
        return m->keep_only (kinds::settings, to_kept (wanted),
                             _("The settings of the invoices were changed."));
    })};
    if (!done)
        return std::unexpected (done.error ());
    return m->settings ();
}

Result<InvoiceSettings>
Invoicing::set_logo (const StoredFile& file)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    auto files {m->books.document_directory ()};
    if (!files || files->size (file.sha256) != file.size)
        return refused ("document.file-missing",
                        "The file of the logotype is not in place.");
    if (file.size > largest_logo)
        return refused ("logo.too-large", "A logotype is at most 1 MB.");
    auto bytes {files->read (file.sha256)};
    auto size {bytes ? image_size (*bytes) : std::nullopt};
    if (!size || size->width < 1 || size->height < 1 || size->width > 4000 ||
        size->height > 4000)
        return refused ("logo.not-an-image",
                        "A logotype is a PNG or JPEG of at most 4000 times 4000 "
                        "pixels.");
    KeptLogo logo {file.sha256, file.size, file.kind};
    auto before {m->current_logo ()};
    if (before && before->sha256 == logo.sha256)
        return m->settings ();
    auto done {m->books.command ([&] () -> Result<void> {
        return m->keep_only (kinds::logo, to_kept (logo),
                             _("The logotype of the invoices was changed."));
    })};
    if (!done)
        return std::unexpected (done.error ());
    return m->settings ();
}

Result<InvoiceSettings>
Invoicing::remove_logo ()
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    if (!m->current_logo ())
        return refused ("logo.not-found", "There is no logotype.");
    auto done {m->books.command ([&] () -> Result<void> {
        return m->keep_only (kinds::logo, to_kept (KeptLogo {}),
                             _("The logotype of the invoices was removed."));
    })};
    if (!done)
        return std::unexpected (done.error ());
    return m->settings ();
}

std::vector<StoredFile>
Invoicing::files () const
{
    std::map<std::string, StoredFile> all;
    if (auto logo {m->current_logo ()})
        all[logo->sha256] = {logo->sha256, logo->size, logo->kind};
    /* What has been on an invoice stays, to show it as it was. */
    for (auto record : m->records ().of_kind (kinds::seller))
        if (auto seller {from_kept<InvoiceSeller> (record->body)};
            seller && !seller->logo.empty ())
            all[seller->logo] = {seller->logo, seller->logo_size,
                                 seller->logo_kind};
    for (auto record : m->records ().of_kind (kinds::invoice_file))
        if (auto file {from_kept<KeptInvoiceFile> (record->body)})
            all[file->sha256] = {file->sha256, file->size, "application/pdf"};
    std::vector<StoredFile> result;
    for (auto& [sha256, file] : all)
        result.push_back (std::move (file));
    return result;
}

Result<std::string>
Invoicing::number_example (const std::string& format, int64_t number,
                           const std::string& use) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    if (number < 1 || number > 999'999'999)
        return refused ("number-format.first-invalid",
                        "A number is from 1 to 999999999.", "number");
    auto read {numbering::Format::read (
        format, use == "invoice" ? numbering::Use::Invoice
                                 : numbering::Use::Register)};
    if (!read)
        return refused (read.error (), "The format of the numbers is wrong.",
                        "format");
    return read->write (number, m->about (m->today (), false, "1001"));
}

std::chrono::year_month_day
Invoicing::Impl::today () const
{
    auto text {gnc_print_time64 (gnc_time (nullptr), "%Y-%m-%d")};
    auto date {vat::parse_date (text ? text : "")};
    g_free (text);
    return date.value_or (std::chrono::year_month_day {});
}

numbering::About
Invoicing::Impl::about (std::chrono::year_month_day date, bool credit,
                        const std::string& party) const
{
    GDate day;
    g_date_clear (&day, 1);
    g_date_set_dmy (&day, static_cast<GDateDay> (static_cast<unsigned> (date.day ())),
                    static_cast<GDateMonth> (static_cast<unsigned> (date.month ())),
                    static_cast<GDateYear> (static_cast<int> (date.year ())));
    auto year {gnc_se_book_get_fiscal_year (books.engine_book (), day)};
    return {date, year.key, credit, party};
}

Result<void>
Invoicing::Impl::keep_only (const char* kind, const std::string& body,
                            const std::string& event)
{
    auto book {books.engine_book ()};
    if (auto kept {only (kind)})
    {
        if (kept->body == body)
            return {};
        if (gnc_se_record_change (book, kept->id, "", body, event))
            return {};
    }
    else
    {
        GncSeRecord made;
        made.kind = kind;
        made.body = body;
        if (!gnc_se_record_add (book, made, event).empty ())
            return {};
    }
    return refused ("invoicing.failed", "It was not kept.");
}

/* --- The registers ---------------------------------------------------- */

namespace
{

/* The next number of a register: after the highest that is written as the
 * format says, whoever chose it. */
template <typename T>
Result<std::string>
next_number (const std::map<std::string, T>& all, const NumberSeries& series)
{
    auto format {numbering::Format::read (series.format, numbering::Use::Register)};
    if (!format)
        return refused (format.error (), "The format of the numbers is wrong.",
                        "number");
    auto next {series.first};
    for (const auto& [id, one] : all)
        if (auto number {format->number_in (one.number)})
            next = std::max (next, *number + 1);
    return format->write (next);
}

template <typename T>
bool
number_taken (const std::map<std::string, T>& all, const std::string& number,
              const std::string& but)
{
    auto wanted {folded_text (number)};
    return std::any_of (all.begin (), all.end (), [&] (const auto& one)
                        { return one.first != but &&
                              folded_text (one.second.number) == wanted; });
}

/* The page of a register that begins after @a after, by name and number. */
template <typename T, typename Text>
Result<Page<T>>
page_of (const std::map<std::string, T>& all, const RegisterQuery& query,
         Text&& texts_of)
{
    auto wanted {folded_text (trimmed (query.text))};
    std::vector<std::pair<std::string, const T*>> found;
    for (const auto& [id, one] : all)
    {
        if (one.hidden && !query.hidden)
            continue;
        if (!wanted.empty ())
        {
            bool there {false};
            for (const auto& text : texts_of (one))
                there |= folded_text (text).find (wanted) != std::string::npos;
            if (!there)
                continue;
        }
        auto key {g_utf8_collate_key (one.name.c_str (), -1)};
        found.emplace_back (std::string {key} + '\0' + one.number + '\0' + id, &one);
        g_free (key);
    }
    std::sort (found.begin (), found.end ());
    auto from {found.begin ()};
    if (!query.after.empty ())
    {
        from = std::find_if (found.begin (), found.end (), [&] (const auto& one)
                             { return one.second->id == query.after; });
        if (from == found.end ())
            return refused ("cursor.invalid",
                            "The list has changed; begin from the start.", "after");
        ++from;
    }
    Page<T> page;
    for (; from != found.end () &&
         page.items.size () < static_cast<size_t> (query.limit); ++from)
        page.items.push_back (*from->second);
    if (from != found.end () && !page.items.empty ())
        page.next = page.items.back ().id;
    return page;
}

const char*
kind_of (PartyKind kind)
{
    return kind == PartyKind::Customer ? kinds::customer
                                       : kinds::supplier;
}

/* "customer.not-found" and "supplier.not-found". */
std::unexpected<Error>
refused_party (PartyKind kind, const char* code, const char* message,
               const char* field = "")
{
    return refused (std::string {kind_of (kind)} + "." + code, message, field);
}

} // namespace

std::map<std::string, Party>&
Invoicing::Impl::register_of (PartyKind kind) const
{
    return kind == PartyKind::Customer ? customers : suppliers;
}

Party
Invoicing::Impl::told (Party party) const
{
    party.in_use = !records ().of_owner (party.id).empty ();
    if (party.address.country.empty () && !party.organisation_number.empty () &&
        !reference::swedish_number (party.organisation_number))
        party.remarks.push_back ("organisation-number.check-digit");
    if (!party.pay_to.plusgiro.empty ())
        if (auto giro {reference::plusgiro (party.pay_to.plusgiro)};
            giro && !giro->checks)
            party.remarks.push_back ("plusgiro.check-digit");
    if ((party.vat == "eu" || party.vat == "construction") &&
        party.vat_number.empty ())
        party.remarks.push_back ("vat-number.missing");
    return party;
}

/* The content as it is to be kept, or why not. */
Result<PartyContent>
Invoicing::Impl::check (PartyKind kind, const PartyContent& content,
                        const std::string& id) const
{
    auto wanted {content};
    wanted.number = one_line (wanted.number);
    wanted.name = one_line (wanted.name);
    for (auto text : {&wanted.contact, &wanted.phone, &wanted.note,
                      &wanted.organisation_number, &wanted.currency})
        *text = trimmed (*text);
    if (wanted.name.empty ())
        return refused_party (kind, "name-missing", "A name is needed.", "name");
    for (auto wrong : {tidy (wanted.address), tidy (wanted.pay_to),
                       tidy_vat_number (wanted.vat_number),
                       tidy_email (wanted.email),
                       wrong_days (wanted.payment_days.value_or (0))})
        if (wrong)
            return std::unexpected (*wrong);
    if (wanted.address.country.empty ())
        if (auto number {reference::swedish_number (wanted.organisation_number)})
            wanted.organisation_number = *number;
    if (!wanted.language.empty () && !is_language (wanted.language))
        return refused ("language.invalid", "sv or en is expected.", "language");
    if (auto wrong {wrong_currency (wanted.currency)})
        return std::unexpected (*wrong);
    static constexpr std::array for_customers {"domestic", "construction", "eu",
                                               "export"};
    static constexpr std::array for_suppliers {"domestic", "construction", "eu",
                                               "import"};
    const auto& ways {kind == PartyKind::Customer ? for_customers : for_suppliers};
    if (std::none_of (ways.begin (), ways.end (), [&] (const char* way)
                      { return wanted.vat == way; }))
        return refused ("request.invalid", "There is no such way to be taxed.",
                        "vat");
    if (!wanted.account.empty ())
        if (auto wrong {wrong_account (wanted.account, "account")})
            return std::unexpected (*wrong);
    const auto& all {register_of (kind)};
    if (wanted.number.empty () && !id.empty ())
        wanted.number = all.at (id).number;
    if (wanted.number.empty ())
    {
        auto chosen {settings ()};
        auto next {next_number (all, kind == PartyKind::Customer
                                         ? chosen.customer_numbers
                                         : chosen.supplier_numbers)};
        if (!next)
            return std::unexpected (next.error ());
        wanted.number = *next;
    }
    if (number_taken (all, wanted.number, id))
        return refused_party (kind, "number-taken",
                              "Another one has the number.", "number");
    return wanted;
}

/* A currency with two decimals; empty is that of the company. */
std::optional<Error>
Invoicing::Impl::wrong_currency (const std::string& code) const
{
    if (code.empty ())
        return std::nullopt;
    auto found {gnc_commodity_table_lookup (
        gnc_commodity_table_get_table (books.engine_book ()),
        GNC_COMMODITY_NS_CURRENCY, code.c_str ())};
    if (!found || gnc_commodity_get_fraction (found) != 100)
        return Error {"currency.unknown",
                      "It is not a currency that invoices can be in.",
                      "currency"};
    return std::nullopt;
}

Result<Page<Party>>
Invoicing::parties (PartyKind kind, const RegisterQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto page {page_of (m->register_of (kind), query, [] (const Party& one)
                        { return std::array {one.number, one.name,
                                             one.organisation_number,
                                             one.vat_number, one.contact,
                                             one.email, one.address.city}; })};
    if (page)
        for (auto& one : page->items)
            one = m->told (std::move (one));
    return page;
}

Result<Party>
Invoicing::party (PartyKind kind, const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    const auto& all {m->register_of (kind)};
    auto found {all.find (id)};
    if (found == all.end ())
        return refused_party (kind, "not-found", "There is no such one.");
    return m->told (found->second);
}

Result<Party>
Invoicing::create_party (PartyKind kind, const PartyContent& content)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (kind, content, "")};
    if (!wanted)
        return std::unexpected (wanted.error ());
    GncSeRecord made;
    made.kind = kind_of (kind);
    made.body = to_kept (*wanted);
    auto done {m->books.command ([&] () -> Result<void> {
        /* Translators: a customer's number and name. */
        auto customer {_("Customer %s was entered: %s.")};
        /* Translators: a supplier's number and name. */
        auto supplier {_("Supplier %s was entered: %s.")};
        made.id = gnc_se_record_add (
            m->books.engine_book (), made,
            said (kind == PartyKind::Customer ? customer : supplier,
                  wanted->number, wanted->name));
        return made.id.empty ()
            ? Result<void> {refused ("invoicing.failed", "It was not kept.")}
            : Result<void> {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return party (kind, made.id);
}

/* For the history: of an IBAN, which may be of a person, only the end. */
static std::string
spelled_out (const PaymentMeans& means)
{
    std::string text;
    auto add {[&text] (const char* what, const std::string& number)
              {
                  if (!number.empty ())
                      text += (text.empty () ? "" : ", ") + (what + number);
              }};
    add ("bankgiro ", means.bankgiro);
    add ("plusgiro ", means.plusgiro);
    if (means.iban.size () > 4)
        add ("IBAN …", means.iban.substr (means.iban.size () - 4));
    /* Translators: no way to pay a supplier is known. */
    return text.empty () ? _("nothing known") : text;
}

Result<Party>
Invoicing::update_party (PartyKind kind, const std::string& id,
                         const PartyContent& content, const std::string& etag)
{
    auto before {party (kind, id)};
    if (!before)
        return before;
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    auto wanted {m->check (kind, content, id)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    auto done {m->books.command ([&] () -> Result<void> {
        /* Translators: a customer's number and name. */
        auto customer {_("Customer %s was changed: %s.")};
        /* Translators: a supplier's number and name. */
        auto supplier {_("Supplier %s was changed: %s.")};
        auto text {said (kind == PartyKind::Customer ? customer : supplier,
                         wanted->number, wanted->name)};
        /* Where money goes is worth a word of its own. */
        if (kind == PartyKind::Supplier && wanted->pay_to != before->pay_to)
            /* Translators: how a supplier was paid before, and how it is paid
             * now: a bankgiro number, for example. */
            text += " " + said (_("It was paid to %s, and is now paid to %s."),
                                spelled_out (before->pay_to),
                                spelled_out (wanted->pay_to));
        if (!gnc_se_record_change (m->books.engine_book (), id, "",
                                   to_kept (*wanted), text))
            return refused ("invoicing.failed", "It was not changed.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return party (kind, id);
}

Result<void>
Invoicing::delete_party (PartyKind kind, const std::string& id,
                         const std::string& etag)
{
    auto before {party (kind, id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    if (before->in_use)
        return refused_party (kind, "in-use",
                              "It has invoices, and can be hidden instead.");
    return m->books.command ([&] () -> Result<void> {
        /* Translators: a customer's number and name. */
        auto customer {_("Customer %s was deleted: %s.")};
        /* Translators: a supplier's number and name. */
        auto supplier {_("Supplier %s was deleted: %s.")};
        if (!gnc_se_record_remove (
                m->books.engine_book (), id,
                said (kind == PartyKind::Customer ? customer : supplier,
                      before->number, before->name)))
            return refused ("invoicing.failed", "It was not deleted.");
        return {};
    });
}

Result<ArticleContent>
Invoicing::Impl::check (const ArticleContent& content, const std::string& id) const
{
    auto wanted {content};
    wanted.number = one_line (wanted.number);
    wanted.name = one_line (wanted.name);
    wanted.unit = one_line (wanted.unit);
    wanted.text = trimmed (wanted.text);
    if (wanted.name.empty ())
        return refused ("article.name-missing", "A name is needed.", "name");
    if (wanted.kind != "service" && wanted.kind != "goods")
        return refused ("request.invalid", "goods or service is expected.",
                        "kind");
    if (!wanted.price.empty ())
    {
        auto price {parse_scaled (wanted.price, 4)};
        if (!price)
            return refused ("amount.invalid", "A price has at most four "
                                              "decimals.", "price");
        wanted.price = write_scaled (*price, 4, 2);
    }
    auto sale {rules ().sale (wanted.vat)};
    if (!sale || sale->taxed != "domestic")
        return refused ("vat-code.unknown", "There is no such VAT code.", "vat");
    if (!wanted.account.empty ())
        if (auto wrong {wrong_account (wanted.account, "account")})
            return std::unexpected (*wrong);
    if (wanted.number.empty () && !id.empty ())
        wanted.number = articles.at (id).number;
    if (wanted.number.empty ())
    {
        auto next {next_number (articles, settings ().article_numbers)};
        if (!next)
            return std::unexpected (next.error ());
        wanted.number = *next;
    }
    if (number_taken (articles, wanted.number, id))
        return refused ("article.number-taken", "Another one has the number.",
                        "number");
    return wanted;
}

Result<Page<Article>>
Invoicing::articles (const RegisterQuery& query) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    return page_of (m->articles, query, [] (const Article& one)
                    { return std::array {one.number, one.name, one.text}; });
}

Result<Article>
Invoicing::article (const std::string& id) const
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto found {m->articles.find (id)};
    if (found == m->articles.end ())
        return refused ("article.not-found", "There is no such article.");
    return found->second;
}

Result<Article>
Invoicing::create_article (const ArticleContent& content)
{
    if (auto usable {m->books.usable ()}; !usable)
        return std::unexpected (usable.error ());
    m->refresh ();
    auto wanted {m->check (content, "")};
    if (!wanted)
        return std::unexpected (wanted.error ());
    GncSeRecord made;
    made.kind = kinds::article;
    made.body = to_kept (*wanted);
    auto done {m->books.command ([&] () -> Result<void> {
        made.id = gnc_se_record_add (
            m->books.engine_book (), made,
            /* Translators: an article's number and name. */
            said (_("Article %s was entered: %s."), wanted->number, wanted->name));
        return made.id.empty ()
            ? Result<void> {refused ("invoicing.failed", "It was not kept.")}
            : Result<void> {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return article (made.id);
}

Result<Article>
Invoicing::update_article (const std::string& id, const ArticleContent& content,
                           const std::string& etag)
{
    auto before {article (id)};
    if (!before)
        return before;
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    auto wanted {m->check (content, id)};
    if (!wanted)
        return std::unexpected (wanted.error ());
    auto done {m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_change (
                m->books.engine_book (), id, "", to_kept (*wanted),
                /* Translators: an article's number and name. */
                said (_("Article %s was changed: %s."), wanted->number,
                      wanted->name)))
            return refused ("invoicing.failed", "It was not changed.");
        return {};
    })};
    if (!done)
        return std::unexpected (done.error ());
    return article (id);
}

/* What was sold is written on the invoices, so nothing is lost with the
 * article. */
Result<void>
Invoicing::delete_article (const std::string& id, const std::string& etag)
{
    auto before {article (id)};
    if (!before)
        return std::unexpected (before.error ());
    if (before->etag != etag)
        return refused ("conflict", "It has been changed by someone else.");
    return m->books.command ([&] () -> Result<void> {
        if (!gnc_se_record_remove (
                m->books.engine_book (), id,
                /* Translators: an article's number and name. */
                said (_("Article %s was deleted: %s."), before->number,
                      before->name)))
            return refused ("invoicing.failed", "It was not deleted.");
        return {};
    });
}

void
Invoicing::listen (RecordListener listener)
{
    m->listener = std::move (listener);
}

void
Invoicing::look () const
{
    m->refresh ();
}

void
Invoicing::guard_vouchers (VoucherGuard guard)
{
    m->guard = std::move (guard);
}

bool
Invoicing::uses_account (const std::string& id) const
{
    m->refresh ();
    auto names {[&] (const auto& all)
                { return std::any_of (all.begin (), all.end (),
                                      [&] (const auto& one)
                                      { return one.second.account == id; }); }};
    auto settings {m->settings ()};
    for (const auto& draft : m->invoices.drafts)
        if (auto content {from_kept<InvoiceContent> (
                m->records ().record (draft)->body)})
            for (const auto& line : content->lines)
                if (line.account == id)
                    return true;
    /* What an invoice will be posted as, once it is paid. */
    for (const auto& [invoice, held] : m->invoices.all)
        if (held.cash)
            if (auto left {m->not_in_books (invoice)}; left.value || left.state)
                if (std::ranges::any_of (m->lines_left (invoice),
                                         [&] (const KeptLine& line)
                                         { return line.account == id; }) ||
                    held.receivable == id || held.state_account == id)
                    return true;
    return names (m->customers) || names (m->suppliers) || names (m->articles) ||
        std::any_of (settings.accounts.begin (), settings.accounts.end (),
                     [&] (const auto& one) { return one.second == id; });
}

} // namespace gcse
