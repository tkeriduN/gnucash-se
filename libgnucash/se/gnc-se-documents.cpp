/********************************************************************\
 * gnc-se-documents.cpp -- GnuCash SE: supporting documents         *
 * Copyright 2026 Isak Adamssvärd                                   *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

/** @file gnc-se-documents.cpp
 *  @brief Implementation of gnc-se-documents.hpp.
 */

#include <config.h>

#include <glib.h>
#include <glib/gi18n.h>

#include <algorithm>
#include <cstdarg>
#include <string_view>
#include <utility>

#include "gnc-se-documents.hpp"

#include <gnc-date.h>
#include <guid.h>
#include <kvp-frame.hpp>
#include <qofbook.h>
#include <qofinstance-p.h>

static const char* STORE_KEY = "gnc-se-document-store";

/* The slots of a book whose backend has no tables for this: one for each
 * document and one for each link, "se-document:<id>" and
 * "se-document-link:<number>". */
static const std::string DOCUMENT_SLOT {"se-document:"};
static const std::string LINK_SLOT {"se-document-link:"};
/* The number of the next document; always in the book. */
static const std::string NEXT_SLOT {"se-document-next"};

/* The kinds of entries in the processing history. That a document was
 * added and that it was removed have kinds of their own, and end with its
 * SHA-256: gnc_se_documents_verify() reads them. */
static const char* EVENT_ADDED = "document";
static const char* EVENT_REMOVED = "document-removed";
static const char* EVENT_OTHER = "document-link";

static std::string
text_printf (const char* format, ...) G_GNUC_PRINTF (1, 2);

static std::string
text_printf (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text {g_strdup_vprintf (format, args)};
    va_end (args);
    std::string result {text};
    g_free (text);
    return result;
}

static std::string
trimmed (const std::string& text)
{
    auto copy {g_strdup (text.c_str ())};
    std::string result {g_strstrip (copy)};
    g_free (copy);
    return result;
}

static std::string
id_of (const GncGUID* guid)
{
    char buffer[GUID_ENCODING_LENGTH + 1];
    guid_to_string_buff (guid, buffer);
    return buffer;
}

static std::string
id_of (const Transaction* trans)
{
    return id_of (xaccTransGetGUID (trans));
}

/* ------------------------------------------------------------------ */
/* The store                                                          */

const GncSeDocument*
GncSeDocumentStore::document (const std::string& id) const
{
    auto found {m_documents.find (id)};
    return found == m_documents.end () ? nullptr : &found->second;
}

static std::vector<const GncSeDocumentLink*>
links_at (const std::multimap<std::string, int64_t>& index,
          const std::map<int64_t, GncSeDocumentLink>& links,
          const std::string& key)
{
    std::vector<const GncSeDocumentLink*> result;
    auto [first, last] = index.equal_range (key);
    for (auto at = first; at != last; ++at)
        result.push_back (&links.at (at->second));
    std::sort (result.begin (), result.end (),
               [] (const GncSeDocumentLink* a, const GncSeDocumentLink* b)
               { return a->number < b->number; });
    return result;
}

std::vector<const GncSeDocumentLink*>
GncSeDocumentStore::links_of_document (const std::string& id) const
{
    return links_at (m_by_document, m_links, id);
}

std::vector<const GncSeDocumentLink*>
GncSeDocumentStore::links_of_trans (const std::string& trans) const
{
    return links_at (m_by_trans, m_links, trans);
}

void
GncSeDocumentStore::fill (const GncSeDocument& document)
{
    m_documents.insert_or_assign (document.id, document);
}

static void
forget (std::multimap<std::string, int64_t>& index, const std::string& key,
        int64_t number)
{
    auto [first, last] = index.equal_range (key);
    for (auto at = first; at != last; ++at)
        if (at->second == number)
        {
            index.erase (at);
            return;
        }
}

void
GncSeDocumentStore::fill (const GncSeDocumentLink& link)
{
    if (auto old {m_links.find (link.number)}; old != m_links.end ())
    {
        forget (m_by_document, old->second.document, link.number);
        forget (m_by_trans, old->second.trans, link.number);
    }
    m_links.insert_or_assign (link.number, link);
    m_by_document.emplace (link.document, link.number);
    m_by_trans.emplace (link.trans, link.number);
}

void
GncSeDocumentStore::empty ()
{
    m_documents.clear ();
    m_links.clear ();
    m_by_document.clear ();
    m_by_trans.clear ();
}

void
GncSeDocumentStore::put (const GncSeDocument& document)
{
    bool is_new {!m_documents.contains (document.id)};
    fill (document);
    save (document, is_new);
}

void
GncSeDocumentStore::put (const GncSeDocumentLink& link)
{
    bool is_new {!m_links.contains (link.number)};
    fill (link);
    save (link, is_new);
}

void
GncSeDocumentStore::remove_document (const std::string& id)
{
    auto found {m_documents.find (id)};
    if (found == m_documents.end ())
        return;
    auto document {std::move (found->second)};
    m_documents.erase (found);
    drop_document (document);
}

void
GncSeDocumentStore::remove_link (int64_t number)
{
    auto found {m_links.find (number)};
    if (found == m_links.end ())
        return;
    auto link {std::move (found->second)};
    forget (m_by_document, link.document, number);
    forget (m_by_trans, link.trans, number);
    m_links.erase (found);
    drop_link (link);
}

int64_t
GncSeDocumentStore::next_document () const
{
    int64_t last = 0;
    for (const auto& [id, document] : m_documents)
        last = std::max (last, document.number);
    return last + 1;
}

int64_t
GncSeDocumentStore::next_link () const
{
    return m_links.empty () ? 1 : m_links.rbegin ()->first + 1;
}

/* ------------------------------------------------------------------ */
/* The slots of the book                                              */

/* A field, as its length and itself, so that nothing in it is taken for
 * the end of it. */
static void
put_field (std::string& out, const std::string& field)
{
    out += std::to_string (field.size ()) + ":" + field;
}

/* The fields again; fewer than were asked for if the text is not one of
 * ours. */
static std::vector<std::string>
fields_of (std::string_view text)
{
    std::vector<std::string> fields;
    while (!text.empty ())
    {
        auto mark {text.find (':')};
        if (mark == std::string_view::npos || mark == 0 || mark > 10 ||
            text.substr (0, mark).find_first_not_of ("0123456789") !=
                std::string_view::npos)
            return {};
        auto length {static_cast<size_t> (
            std::stoull (std::string {text.substr (0, mark)}))};
        text.remove_prefix (mark + 1);
        if (length > text.size ())
            return {};
        fields.emplace_back (text.substr (0, length));
        text.remove_prefix (length);
    }
    return fields;
}

static int64_t
number_of (const std::string& text)
{
    return g_ascii_strtoll (text.c_str (), nullptr, 10);
}

static QofInstance*
inst (const QofBook* book)
{
    return QOF_INSTANCE (const_cast<QofBook*> (book));
}

namespace
{

/* Writes each change to the slots of its book. */
class SlotStore : public GncSeDocumentStore
{
public:
    explicit SlotStore (QofBook* book) : m_book {book} { read (); }

private:
    void read ()
    {
        auto slots {qof_instance_get_slots (inst (m_book))};
        if (!slots)
            return;
        for (const auto& prefix : {DOCUMENT_SLOT, LINK_SLOT})
        {
            std::vector<std::string> texts;
            slots->for_each_slot_prefix (
                prefix,
                [] (const char*, KvpValue* value, std::vector<std::string>& found)
                {
                    if (auto text {value->get<const char*> ()})
                        found.emplace_back (text);
                },
                texts);
            for (const auto& text : texts)
            {
                auto f {fields_of (text)};
                if (prefix == DOCUMENT_SLOT && f.size () == 9)
                    fill (GncSeDocument {f[0], number_of (f[1]), f[2], f[3],
                                         number_of (f[4]), f[5], f[6],
                                         number_of (f[7]), f[8]});
                else if (prefix == LINK_SLOT && f.size () == 8)
                    fill (GncSeDocumentLink {number_of (f[0]), f[1], f[2],
                                             number_of (f[3]), f[4],
                                             number_of (f[5]), f[6], f[7]});
            }
        }
    }

    void set (const std::string& slot, const std::vector<std::string>& fields)
    {
        std::string text;
        for (const auto& field : fields)
            put_field (text, field);
        edited ([&] {
            /* The slot takes ownership of the string. */
            qof_instance_set_path_kvp<const char*> (
                inst (m_book), g_strdup (text.c_str ()), {slot});
        });
    }

    void remove (const std::string& slot)
    {
        edited ([&] { qof_instance_slot_path_delete (inst (m_book), {slot}); });
    }

    template <typename Work> void edited (Work&& work)
    {
        qof_book_begin_edit (m_book);
        work ();
        qof_instance_set_dirty (inst (m_book));
        qof_book_commit_edit (m_book);
    }

    void save (const GncSeDocument& d, bool) override
    {
        set (DOCUMENT_SLOT + d.id,
             {d.id, std::to_string (d.number), d.name, d.kind,
              std::to_string (d.size), d.sha256, d.note,
              std::to_string (d.added), d.added_by});
    }
    void save (const GncSeDocumentLink& l, bool) override
    {
        set (LINK_SLOT + std::to_string (l.number),
             {std::to_string (l.number), l.document, l.trans,
              std::to_string (l.linked), l.linked_by, std::to_string (l.struck),
              l.struck_by, l.reason});
    }
    void drop_document (const GncSeDocument& d) override
    {
        remove (DOCUMENT_SLOT + d.id);
    }
    void drop_link (const GncSeDocumentLink& l) override
    {
        remove (LINK_SLOT + std::to_string (l.number));
    }

    QofBook* m_book;
};

} // namespace

using Holder = std::shared_ptr<GncSeDocumentStore>;

std::shared_ptr<GncSeDocumentStore>
gnc_se_book_get_document_store (const QofBook* book)
{
    g_return_val_if_fail (book, nullptr);
    auto holder {static_cast<Holder*> (qof_book_get_data (book, STORE_KEY))};
    return holder ? *holder : nullptr;
}

static void
attach (QofBook* book, Holder store)
{
    delete static_cast<Holder*> (qof_book_get_data (book, STORE_KEY));
    qof_book_set_data_fin (book, STORE_KEY,
                           store ? new Holder {std::move (store)} : nullptr,
                           [] (QofBook*, gpointer, gpointer data)
                           { delete static_cast<Holder*> (data); });
}

static GncSeDocumentStore&
store_of (const QofBook* book)
{
    if (auto store {gnc_se_book_get_document_store (book)})
        return *store; /* The book holds it too. */
    auto mine {const_cast<QofBook*> (book)};
    attach (mine, std::make_shared<SlotStore> (mine));
    return *gnc_se_book_get_document_store (book);
}

const GncSeDocumentStore&
gnc_se_book_get_documents (const QofBook* book)
{
    return store_of (book);
}

void
gnc_se_book_set_document_store (QofBook* book,
                                std::shared_ptr<GncSeDocumentStore> store)
{
    g_return_if_fail (book && store);
    /* What the book has is moved, unless the store has it already: it is
     * read from the slots or from another backend's store. */
    auto old {gnc_se_book_get_document_store (book)};
    if (!old)
        old = std::make_shared<SlotStore> (book);
    if (old != store)
    {
        for (const auto& [id, document] : old->documents ())
            if (!store->document (id))
                store->put (document);
        for (const auto& [number, link] : old->links ())
            if (!store->links ().contains (number))
                store->put (link);
    }
    if (dynamic_cast<SlotStore*> (old.get ()) && !old->documents ().empty ())
    {
        /* The book is not saved here; the backend that calls saves it. */
        for (const auto& [id, document] : old->documents ())
            qof_instance_slot_path_delete (inst (book), {DOCUMENT_SLOT + id});
        for (const auto& [number, link] : old->links ())
            qof_instance_slot_path_delete (
                inst (book), {LINK_SLOT + std::to_string (number)});
        qof_instance_set_dirty (inst (book));
    }
    attach (book, std::move (store));
}

void
gnc_se_documents_to_book (QofBook* book)
{
    g_return_if_fail (book);
    auto old {gnc_se_book_get_document_store (book)};
    if (!old || dynamic_cast<SlotStore*> (old.get ()))
        return;
    auto slots {std::make_shared<SlotStore> (book)};
    for (const auto& [id, document] : old->documents ())
        slots->put (document);
    for (const auto& [number, link] : old->links ())
        slots->put (link);
    attach (book, std::move (slots));
}

/* ------------------------------------------------------------------ */
/* What is done with them                                             */

/* The transaction as the history speaks of it: its voucher number, or its
 * date and description while it has none. */
static std::string
name_of (const Transaction* trans)
{
    auto voucher {gnc_se_trans_get_voucher (trans)};
    if (!voucher.empty ())
        return voucher;
    char date[MAX_DATE_LENGTH + 1] = "";
    auto posted {xaccTransGetDatePostedGDate (trans)};
    qof_print_gdate (date, sizeof date, &posted);
    auto description {xaccTransGetDescription (trans)};
    /* Translators: a transaction without a voucher number, as its date
     * and its description. */
    return text_printf (_("%s %s (not posted)"), date,
                        description ? description : "");
}

std::optional<GncSeDocument>
gnc_se_document_add (QofBook* book, const GncSeDocument& what)
{
    g_return_val_if_fail (book, std::nullopt);
    auto document {what};
    document.name = trimmed (what.name);
    document.note = trimmed (what.note);
    if (document.name.empty () || document.sha256.size () != 64)
        return std::nullopt;
    auto& store {store_of (book)};
    auto guid {guid_new_return ()};
    document.id = id_of (&guid);
    document.added = gnc_time (nullptr);
    document.added_by = gnc_se_get_actor ();

    /* One edit of the book for all of it. The number is never given
     * again, also when the last document has been removed. */
    qof_book_begin_edit (book);
    auto next {qof_instance_get_path_kvp<int64_t> (inst (book), {NEXT_SLOT})};
    document.number = std::max (store.next_document (), next.value_or (1));
    qof_instance_set_path_kvp<int64_t> (inst (book), document.number + 1,
                                        {NEXT_SLOT});
    qof_instance_set_dirty (inst (book));
    store.put (document);
    /* Translators: the first %s is the name of a file, the second a
     * checksum of what is in it. The checksum has to come last. */
    gnc_se_history_record (
        book, EVENT_ADDED,
        text_printf (_("The document \"%s\" was added. SHA-256 %s"),
                     document.name.c_str (), document.sha256.c_str ()));
    qof_book_commit_edit (book);
    return document;
}

GncSeDocumentFault
gnc_se_document_change (QofBook* book, const std::string& id,
                        const std::string& name, const std::string& note)
{
    g_return_val_if_fail (book, GncSeDocumentFault::UNKNOWN);
    auto& store {store_of (book)};
    auto found {store.document (id)};
    if (!found)
        return GncSeDocumentFault::UNKNOWN;
    auto changed {*found};
    changed.name = trimmed (name);
    changed.note = trimmed (note);
    if (changed.name.empty ())
        return GncSeDocumentFault::NAME_MISSING;
    if (changed.name == found->name && changed.note == found->note)
        return GncSeDocumentFault::NONE;
    auto old_name {found->name};
    auto old_note {found->note};
    store.put (changed);
    if (old_name != changed.name)
        gnc_se_history_record (
            book, EVENT_OTHER,
            /* Translators: the first %s is the new name of a document, the
             * second the name it had. */
            text_printf (_("The document \"%s\" got its name; it was "
                           "called \"%s\"."),
                         changed.name.c_str (), old_name.c_str ()));
    if (old_note != changed.note)
        gnc_se_history_record (
            book, EVENT_OTHER,
            old_note.empty ()
                ? text_printf (_("The document \"%s\" got a note."),
                               changed.name.c_str ())
                /* Translators: the first %s is the name of a document, the
                 * second the note that it had. */
                : text_printf (_("The note on the document \"%s\" was "
                                 "changed; it was \"%s\"."),
                               changed.name.c_str (), old_note.c_str ()));
    return GncSeDocumentFault::NONE;
}

static Transaction*
trans_of (QofBook* book, const GncSeDocumentLink& link)
{
    GncGUID guid;
    return string_to_guid (link.trans.c_str (), &guid)
        ? xaccTransLookup (&guid, book) : nullptr;
}

GncSeDocumentFault
gnc_se_document_remove (QofBook* book, const std::string& id)
{
    g_return_val_if_fail (book, GncSeDocumentFault::UNKNOWN);
    auto& store {store_of (book)};
    auto found {store.document (id)};
    if (!found)
        return GncSeDocumentFault::UNKNOWN;
    auto links {store.links_of_document (id)};
    for (auto link : links)
        if (auto trans {trans_of (book, *link)};
            trans && gnc_se_trans_is_locked (trans))
            return GncSeDocumentFault::POSTED;
    std::vector<int64_t> numbers;
    for (auto link : links)
        numbers.push_back (link->number);
    for (auto number : numbers)
        store.remove_link (number);
    auto document {*found};
    store.remove_document (id);
    /* Translators: the first %s is the name of a file, the second a
     * checksum of what is in it. The checksum has to come last. */
    gnc_se_history_record (
        book, EVENT_REMOVED,
        text_printf (_("The document \"%s\" was removed. SHA-256 %s"),
                     document.name.c_str (), document.sha256.c_str ()));
    return GncSeDocumentFault::NONE;
}

/* The link between the two, if there is one. */
static const GncSeDocumentLink*
link_between (const GncSeDocumentStore& store, const std::string& id,
              const Transaction* trans)
{
    auto wanted {id_of (trans)};
    for (auto link : store.links_of_document (id))
        if (link->trans == wanted)
            return link;
    return nullptr;
}

GncSeDocumentFault
gnc_se_document_link (const std::string& id, Transaction* trans)
{
    g_return_val_if_fail (trans, GncSeDocumentFault::UNKNOWN);
    auto book {xaccTransGetBook (trans)};
    auto& store {store_of (book)};
    auto document {store.document (id)};
    if (!document)
        return GncSeDocumentFault::UNKNOWN;
    if (link_between (store, id, trans))
        return GncSeDocumentFault::LINKED_ALREADY;
    GncSeDocumentLink link;
    link.number = store.next_link ();
    link.document = id;
    link.trans = id_of (trans);
    link.linked = gnc_time (nullptr);
    link.linked_by = gnc_se_get_actor ();
    store.put (link);
    /* Translators: the name of a document, then a voucher. */
    gnc_se_history_record (
        book, EVENT_OTHER,
        text_printf (_("The document \"%s\" was put on the voucher %s."),
                     document->name.c_str (), name_of (trans).c_str ()));
    return GncSeDocumentFault::NONE;
}

static void
take_off (QofBook* book, GncSeDocumentStore& store, const GncSeDocumentLink& link,
          const Transaction* trans)
{
    auto document {store.document (link.document)};
    auto name {document ? document->name : link.document};
    store.remove_link (link.number);
    /* Translators: the name of a document, then a voucher. */
    gnc_se_history_record (
        book, EVENT_OTHER,
        text_printf (_("The document \"%s\" was taken off the voucher %s."),
                     name.c_str (), name_of (trans).c_str ()));
}

GncSeDocumentFault
gnc_se_document_unlink (const std::string& id, Transaction* trans)
{
    g_return_val_if_fail (trans, GncSeDocumentFault::UNKNOWN);
    auto book {xaccTransGetBook (trans)};
    auto& store {store_of (book)};
    auto link {link_between (store, id, trans)};
    if (!link)
        return GncSeDocumentFault::UNKNOWN;
    if (gnc_se_trans_is_locked (trans))
        return GncSeDocumentFault::POSTED;
    take_off (book, store, *link, trans);
    return GncSeDocumentFault::NONE;
}

GncSeDocumentFault
gnc_se_document_strike (const std::string& id, Transaction* trans,
                        const std::string& reason)
{
    g_return_val_if_fail (trans, GncSeDocumentFault::UNKNOWN);
    auto book {xaccTransGetBook (trans)};
    auto& store {store_of (book)};
    auto found {link_between (store, id, trans)};
    if (!found)
        return GncSeDocumentFault::UNKNOWN;
    if (!gnc_se_trans_is_locked (trans))
        return GncSeDocumentFault::NOT_POSTED;
    if (found->struck)
        return GncSeDocumentFault::STRUCK_ALREADY;
    auto why {trimmed (reason)};
    if (why.empty ())
        return GncSeDocumentFault::REASON_MISSING;
    auto link {*found};
    link.struck = gnc_time (nullptr);
    link.struck_by = gnc_se_get_actor ();
    link.reason = why;
    store.put (link);
    auto document {store.document (id)};
    /* Translators: the name of a document, a voucher, and why. */
    gnc_se_history_record (
        book, EVENT_OTHER,
        text_printf (_("The document \"%s\" on the voucher %s was struck out "
                       "as wrong. Reason: %s"),
                     document ? document->name.c_str () : id.c_str (),
                     name_of (trans).c_str (), why.c_str ()));
    return GncSeDocumentFault::NONE;
}

void
gnc_se_trans_drop_documents (Transaction* trans)
{
    g_return_if_fail (trans);
    if (gnc_se_trans_is_locked (trans))
        return;
    auto book {xaccTransGetBook (trans)};
    auto& store {store_of (book)};
    std::vector<GncSeDocumentLink> links;
    for (auto link : store.links_of_trans (id_of (trans)))
        links.push_back (*link);
    for (const auto& link : links)
        take_off (book, store, link, trans);
}

void
gnc_se_trans_share_documents (const Transaction* from, Transaction* to)
{
    g_return_if_fail (from && to);
    std::vector<std::string> ids;
    for (auto link : store_of (xaccTransGetBook (from))
                         .links_of_trans (id_of (from)))
        if (!link->struck)
            ids.push_back (link->document);
    for (const auto& id : ids)
        gnc_se_document_link (id, to);
}

/* ------------------------------------------------------------------ */
/* The check                                                          */

void
gnc_se_documents_verify (QofBook* book, std::vector<GncSeIssue>& issues)
{
    g_return_if_fail (book);
    const auto& store {store_of (book)};

    /* How many documents there are to be of each checksum, according to
     * the history; its chain protects what it says. */
    std::map<std::string, int64_t> expected;
    for (const auto& event : gnc_se_book_get_history (book))
    {
        bool added {event.type == EVENT_ADDED};
        if ((!added && event.type != EVENT_REMOVED) || event.text.size () < 64)
            continue;
        expected[event.text.substr (event.text.size () - 64)] += added ? 1 : -1;
    }
    for (const auto& [id, document] : store.documents ())
        if (--expected[document.sha256] < 0)
            issues.push_back ({GncSeIssueType::DOCUMENT_CHANGED, "", "",
                               document.number, 0, *guid_null ()});
    /* Ones that the history knows of and that are not there. */
    for (const auto& [sha256, missing] : expected)
        if (missing > 0)
            issues.push_back ({GncSeIssueType::DOCUMENT_MISSING, "", "", 0,
                               missing, *guid_null ()});

    for (const auto& [number, link] : store.links ())
        if (!store.document (link.document) || !trans_of (book, link))
            issues.push_back ({GncSeIssueType::DOCUMENT_LINK_BROKEN, "", "",
                               number, 0, *guid_null ()});
}
