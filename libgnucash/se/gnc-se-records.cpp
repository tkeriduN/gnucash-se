/********************************************************************\
 * gnc-se-records.cpp -- GnuCash SE: business records              *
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

/** @file gnc-se-records.cpp
 *  @brief Implementation of gnc-se-records.hpp.
 */

#include <config.h>

#include <glib.h>

#include <algorithm>
#include <utility>

#include "gnc-se-records.hpp"
#include "gnc-se-documents.hpp"
#include "gnc-se-text.hpp"

#include <kvp-frame.hpp>
#include <qofbook.h>
#include <qofinstance-p.h>

using namespace gnc_se_text;

static const char* STORE_KEY = "gnc-se-record-store";

/* The slots of a book whose backend has no table for this: one for each
 * record. */
static const std::string RECORD_SLOT {"se-record-body:"};
/* The number that comes next of a kind; always in the book. */
static const std::string NEXT_SLOT {"se-record-next:"};
/* On a transaction: the record that it goes with. In gnc-se.cpp it is part
 * of what is protected. */
static const std::string MARK_SLOT {"se-record"};

/* That a record was sealed and that it was withdrawn; the entries end with
 * its checksum, and gnc_se_records_verify() reads them. */
static const char* EVENT_SEALED = "record";
static const char* EVENT_WITHDRAWN = "record-removed";
static const char* EVENT_REGISTER = "register";

static constexpr int64_t MOST_NUMBER {999999999};
static constexpr size_t SHA256_LENGTH {64};

/* ------------------------------------------------------------------ */
/* The store                                                          */

const GncSeRecord*
GncSeRecordStore::record (const std::string& id) const
{
    auto found {m_records.find (id)};
    return found == m_records.end () ? nullptr : &found->second;
}

std::vector<const GncSeRecord*>
GncSeRecordStore::at (const Index& index, const std::string& key) const
{
    std::vector<const GncSeRecord*> result;
    for (auto found = index.lower_bound ({key, {INT64_MIN, ""}});
         found != index.end () && found->first == key; ++found)
        result.push_back (&m_records.at (found->second.second));
    return result;
}

std::vector<const GncSeRecord*>
GncSeRecordStore::of_kind (const std::string& kind) const
{
    return at (m_by_kind, kind);
}

std::vector<const GncSeRecord*>
GncSeRecordStore::of_owner (const std::string& owner) const
{
    return at (m_by_owner, owner);
}

int64_t
GncSeRecordStore::last_number (const std::string& kind) const
{
    auto after {m_numbers.upper_bound ({kind, INT64_MAX})};
    if (after == m_numbers.begin ())
        return 0;
    --after;
    return after->first == kind ? after->second : 0;
}

void
GncSeRecordStore::forget (const GncSeRecord& record)
{
    m_by_kind.erase ({record.kind, {record.made, record.id}});
    if (!record.owner.empty ())
        m_by_owner.erase ({record.owner, {record.made, record.id}});
    if (record.number)
        m_numbers.erase ({record.kind, record.number});
}

void
GncSeRecordStore::fill (const GncSeRecord& record)
{
    if (auto old {m_records.find (record.id)}; old != m_records.end ())
        forget (old->second);
    m_records.insert_or_assign (record.id, record);
    m_by_kind.insert ({record.kind, {record.made, record.id}});
    if (!record.owner.empty ())
        m_by_owner.insert ({record.owner, {record.made, record.id}});
    if (record.number)
        m_numbers.insert ({record.kind, record.number});
}

void
GncSeRecordStore::empty ()
{
    m_records.clear ();
    m_by_kind.clear ();
    m_by_owner.clear ();
    m_numbers.clear ();
    m_changed.clear ();
    m_all_changed = true;
}

void
GncSeRecordStore::put (const GncSeRecord& record)
{
    bool is_new {!m_records.contains (record.id)};
    fill (record);
    m_changed.push_back (record.id);
    save (record, is_new);
}

void
GncSeRecordStore::remove (const std::string& id)
{
    auto found {m_records.find (id)};
    if (found == m_records.end ())
        return;
    auto record {std::move (found->second)};
    m_records.erase (found);
    forget (record);
    m_changed.push_back (id);
    drop (record);
}

GncSeRecordStore::Changed
GncSeRecordStore::take_changed ()
{
    Changed result {std::exchange (m_all_changed, false),
                    std::exchange (m_changed, {})};
    if (result.all)
        result.ids.clear ();
    return result;
}

/* ------------------------------------------------------------------ */
/* The slots of the book                                              */

static QofInstance*
inst (const QofBook* book)
{
    return QOF_INSTANCE (const_cast<QofBook*> (book));
}

static QofInstance*
inst (const Transaction* trans)
{
    return QOF_INSTANCE (const_cast<Transaction*> (trans));
}

namespace
{

/* Writes each change to the slots of its book. */
class SlotStore : public GncSeRecordStore
{
public:
    explicit SlotStore (QofBook* book) : m_book {book} { read (); }

private:
    void read ()
    {
        auto slots {qof_instance_get_slots (inst (m_book))};
        if (!slots)
            return;
        std::vector<std::string> texts;
        slots->for_each_slot_prefix (
            RECORD_SLOT,
            [] (const char*, KvpValue* value, std::vector<std::string>& found)
            {
                if (auto text {value->get<const char*> ()})
                    found.emplace_back (text);
            },
            texts);
        for (const auto& text : texts)
            if (auto f {fields_of (text)}; f.size () == 9)
                fill (GncSeRecord {f[0], f[1], number_of (f[2]), f[3], f[4], f[5],
                                   f[6] == "1", number_of (f[7]), f[8]});
    }

    template <typename Work> void edited (Work&& work)
    {
        qof_book_begin_edit (m_book);
        work ();
        qof_instance_set_dirty (inst (m_book));
        qof_book_commit_edit (m_book);
    }

    void save (const GncSeRecord& r, bool) override
    {
        std::string text;
        for (const auto& field : {r.id, r.kind, std::to_string (r.number),
                                  r.owner, r.trans, r.body,
                                  std::string {r.sealed ? "1" : "0"},
                                  std::to_string (r.made), r.made_by})
            put_field (text, field);
        edited ([&] {
            /* The slot takes ownership of the string. */
            qof_instance_set_path_kvp<const char*> (
                inst (m_book), g_strdup (text.c_str ()), {RECORD_SLOT + r.id});
        });
    }
    void drop (const GncSeRecord& r) override
    {
        edited ([&] {
            qof_instance_slot_path_delete (inst (m_book), {RECORD_SLOT + r.id});
        });
    }

    QofBook* m_book;
};

} // namespace

using Holder = std::shared_ptr<GncSeRecordStore>;

std::shared_ptr<GncSeRecordStore>
gnc_se_book_get_record_store (const QofBook* book)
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

static GncSeRecordStore&
store_of (const QofBook* book)
{
    if (auto store {gnc_se_book_get_record_store (book)})
        return *store; /* The book holds it too. */
    auto mine {const_cast<QofBook*> (book)};
    attach (mine, std::make_shared<SlotStore> (mine));
    return *gnc_se_book_get_record_store (book);
}

const GncSeRecordStore&
gnc_se_book_get_records (const QofBook* book)
{
    return store_of (book);
}

GncSeRecordStore::Changed
gnc_se_take_changed_records (QofBook* book)
{
    return store_of (book).take_changed ();
}

void
gnc_se_book_set_record_store (QofBook* book,
                              std::shared_ptr<GncSeRecordStore> store)
{
    g_return_if_fail (book && store);
    /* What the book has is moved, unless the store has it already: it is
     * read from the slots or from another backend's store. */
    auto old {gnc_se_book_get_record_store (book)};
    if (!old)
        old = std::make_shared<SlotStore> (book);
    if (old != store)
        for (const auto& [id, record] : old->records ())
            if (!store->record (id))
                store->put (record);
    if (dynamic_cast<SlotStore*> (old.get ()) && !old->records ().empty ())
    {
        /* The book is not saved here; the backend that calls saves it. */
        for (const auto& [id, record] : old->records ())
            qof_instance_slot_path_delete (inst (book), {RECORD_SLOT + id});
        qof_instance_set_dirty (inst (book));
    }
    attach (book, std::move (store));
}

void
gnc_se_records_to_book (QofBook* book)
{
    g_return_if_fail (book);
    auto old {gnc_se_book_get_record_store (book)};
    if (!old || dynamic_cast<SlotStore*> (old.get ()))
        return;
    auto slots {std::make_shared<SlotStore> (book)};
    for (const auto& [id, record] : old->records ())
        slots->put (record);
    attach (book, std::move (slots));
}

/* ------------------------------------------------------------------ */
/* What is done with them                                             */

static bool
is_kind (const std::string& kind)
{
    return !kind.empty () && kind.size () <= 32 &&
        std::all_of (kind.begin (), kind.end (), [] (unsigned char c)
                     { return g_ascii_islower (c) || c == '-'; });
}

/* What is in a sealed record, in one way only. Changing it makes every
 * record that there is read as changed. */
static std::string
checksum (const GncSeRecord& r)
{
    std::string text;
    for (const auto& field : {std::string {"gnc-se-record-1"}, r.id, r.kind,
                              std::to_string (r.number), r.owner, r.trans,
                              r.body, std::to_string (r.made), r.made_by})
        put_field (text, field);
    auto hex {g_compute_checksum_for_data (
            G_CHECKSUM_SHA256, reinterpret_cast<const guchar*> (text.data ()),
            text.size ())};
    std::string result {hex};
    g_free (hex);
    return result;
}

int64_t
gnc_se_record_next_number (const QofBook* book, const std::string& kind)
{
    g_return_val_if_fail (book, 1);
    auto next {qof_instance_get_path_kvp<int64_t> (inst (book),
                                                   {NEXT_SLOT + kind})};
    return std::max (store_of (book).last_number (kind) + 1, next.value_or (1));
}

static void
set_next_number (QofBook* book, const std::string& kind, int64_t next)
{
    qof_book_begin_edit (book);
    qof_instance_set_path_kvp<int64_t> (inst (book), next, {NEXT_SLOT + kind});
    qof_instance_set_dirty (inst (book));
    qof_book_commit_edit (book);
}

bool
gnc_se_record_begin_numbers (QofBook* book, const std::string& kind,
                             int64_t first)
{
    g_return_val_if_fail (book, false);
    if (!is_kind (kind) || first < 1 || first > MOST_NUMBER)
        return false;
    if (first == gnc_se_record_next_number (book, kind))
        return true;
    if (store_of (book).last_number (kind) != 0)
        return false;
    set_next_number (book, kind, first);
    return true;
}

/* Whether the parts of a record that the engine knows of are right. */
static bool
is_right (const QofBook* book, const GncSeRecord& what)
{
    const auto& store {store_of (book)};
    return is_kind (what.kind) && !what.body.empty () &&
        (what.owner.empty () || store.record (what.owner)) &&
        what.number >= 0 && what.number <= MOST_NUMBER;
}

std::string
gnc_se_record_add (QofBook* book, const GncSeRecord& what,
                   const std::string& event)
{
    g_return_val_if_fail (book, "");
    if (!is_right (book, what) ||
        (what.number &&
         what.number != gnc_se_record_next_number (book, what.kind)))
        return "";
    auto record {what};
    auto guid {guid_new_return ()};
    record.id = id_of (&guid);
    record.trans.clear ();
    record.sealed = false;
    record.made = gnc_time (nullptr);
    record.made_by = gnc_se_get_actor ();
    if (record.number)
        set_next_number (book, record.kind, record.number + 1);
    store_of (book).put (record);
    if (!event.empty ())
        gnc_se_history_record (book, EVENT_REGISTER, event);
    return record.id;
}

bool
gnc_se_record_change (QofBook* book, const std::string& id,
                      const std::string& owner, const std::string& body,
                      const std::string& event)
{
    g_return_val_if_fail (book, false);
    auto& store {store_of (book)};
    auto found {store.record (id)};
    if (!found || found->sealed)
        return false;
    auto record {*found};
    record.owner = owner;
    record.body = body;
    if (!is_right (book, record) || owner == id)
        return false;
    if (record.owner == found->owner && record.body == found->body)
        return true;
    store.put (record);
    if (!event.empty ())
        gnc_se_history_record (book, EVENT_REGISTER, event);
    return true;
}

bool
gnc_se_record_remove (QofBook* book, const std::string& id,
                      const std::string& event)
{
    g_return_val_if_fail (book, false);
    auto& store {store_of (book)};
    auto found {store.record (id)};
    if (!found || found->sealed || !store.of_owner (id).empty ())
        return false;
    store.remove (id);
    if (!event.empty ())
        gnc_se_history_record (book, EVENT_REGISTER, event);
    return true;
}

static Transaction*
trans_of (QofBook* book, const std::string& id)
{
    GncGUID guid;
    return string_to_guid (id.c_str (), &guid) ? xaccTransLookup (&guid, book)
                                               : nullptr;
}

static void
set_mark (Transaction* trans, const std::string& id)
{
    xaccTransBeginEdit (trans);
    qof_instance_set_path_kvp<const char*> (inst (trans), g_strdup (id.c_str ()),
                                            {MARK_SLOT});
    qof_instance_set_dirty (inst (trans));
    xaccTransCommitEdit (trans);
}

std::string
gnc_se_trans_get_record (const Transaction* trans)
{
    g_return_val_if_fail (trans, "");
    auto id {qof_instance_get_path_kvp<const char*> (inst (trans), {MARK_SLOT})};
    return id && *id ? *id : "";
}

std::string
gnc_se_record_seal (QofBook* book, const GncSeRecord& what, Transaction* trans,
                    const std::string& event, const Transaction* refers_to)
{
    g_return_val_if_fail (book && !event.empty (), "");
    g_return_val_if_fail (!trans || !refers_to, "");
    auto& store {store_of (book)};
    auto open {what.id.empty () ? nullptr : store.record (what.id)};
    if (!what.id.empty () &&
        (!open || open->sealed || open->kind != what.kind || open->number))
        return "";
    if (!is_right (book, what) || (open && what.owner == what.id) ||
        (what.number &&
         what.number != gnc_se_record_next_number (book, what.kind)) ||
        (trans && (gnc_se_trans_is_locked (trans) ||
                   !gnc_se_trans_get_record (trans).empty ())))
        return "";

    auto record {what};
    if (!open)
    {
        auto guid {guid_new_return ()};
        record.id = id_of (&guid);
    }
    record.trans = trans ? id_of (trans) : refers_to ? id_of (refers_to) : "";
    record.sealed = true;
    record.made = gnc_time (nullptr);
    record.made_by = gnc_se_get_actor ();
    if (trans)
        set_mark (trans, record.id);
    if (record.number)
        set_next_number (book, record.kind, record.number + 1);
    store.put (record);
    gnc_se_history_record (book, EVENT_SEALED,
                           event + " SHA-256 " + checksum (record));
    return record.id;
}

bool
gnc_se_record_withdraw (QofBook* book, const std::string& id,
                        const std::string& event)
{
    g_return_val_if_fail (book && !event.empty (), false);
    auto& store {store_of (book)};
    auto found {store.record (id)};
    if (!found || !found->sealed || found->number ||
        !store.of_owner (id).empty ())
        return false;
    auto trans {trans_of (book, found->trans)};
    /* Not one that it only refers to. */
    if (trans && gnc_se_trans_get_record (trans) != id)
        trans = nullptr;
    if (trans && gnc_se_trans_is_locked (trans))
        return false;
    auto sum {checksum (*found)};
    store.remove (id);
    gnc_se_history_record (book, EVENT_WITHDRAWN, event + " SHA-256 " + sum);
    if (trans)
    {
        gnc_se_trans_drop_documents (trans);
        xaccTransBeginEdit (trans);
        xaccTransDestroy (trans);
        xaccTransCommitEdit (trans);
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* The check                                                          */

void
gnc_se_records_verify (QofBook* book, std::vector<GncSeIssue>& issues)
{
    g_return_if_fail (book);
    const auto& store {store_of (book)};

    /* The sealed records that there are to be, by their checksums. */
    std::map<std::string, int64_t> expected;
    for (const auto& event : gnc_se_book_get_history (book))
    {
        bool sealed {event.type == EVENT_SEALED};
        if ((!sealed && event.type != EVENT_WITHDRAWN) ||
            event.text.size () < SHA256_LENGTH)
            continue;
        expected[event.text.substr (event.text.size () - SHA256_LENGTH)] +=
            sealed ? 1 : -1;
    }

    /* For a record the kind is where a voucher has its series. */
    std::map<std::string, std::pair<int64_t, int64_t>> numbers;
    for (const auto& [id, record] : store.records ())
    {
        if (!record.sealed)
            continue;
        if (--expected[checksum (record)] < 0)
            issues.push_back ({GncSeIssueType::RECORD_CHANGED, record.kind, "",
                               record.number, 0, *guid_null ()});
        if (!record.trans.empty () && !trans_of (book, record.trans))
            issues.push_back ({GncSeIssueType::RECORD_VOUCHER_BROKEN,
                               record.kind, "", record.number, 0, *guid_null ()});
        if (record.number)
        {
            auto& [first, count] = numbers[record.kind];
            first = first ? std::min (first, record.number) : record.number;
            ++count;
        }
    }
    for (const auto& [sum, missing] : expected)
        if (missing > 0)
            issues.push_back ({GncSeIssueType::RECORD_CHANGED, "", "", 0,
                               missing, *guid_null ()});
    for (const auto& [kind, of] : numbers)
        if (auto missing {gnc_se_record_next_number (book, kind) - of.first -
                          of.second}; missing > 0)
            issues.push_back ({GncSeIssueType::RECORD_GAP, kind, "", 0, missing,
                               *guid_null ()});

    /* What the transactions say of the records. */
    struct Look
    {
        const GncSeRecordStore& store;
        std::vector<GncSeIssue>& issues;
    } look {store, issues};
    qof_collection_foreach (
        qof_book_get_collection (book, GNC_ID_TRANS),
        [] (QofInstance* instance, gpointer data)
        {
            auto into {static_cast<Look*> (data)};
            auto trans {GNC_TRANSACTION (instance)};
            auto id {gnc_se_trans_get_record (trans)};
            if (id.empty ())
                return;
            auto record {into->store.record (id)};
            if (!record || !record->sealed || record->trans != id_of (trans))
                into->issues.push_back (
                    {GncSeIssueType::RECORD_VOUCHER_BROKEN,
                     record ? record->kind : "", "", record ? record->number : 0,
                     0, *xaccTransGetGUID (trans)});
        },
        &look);
}
