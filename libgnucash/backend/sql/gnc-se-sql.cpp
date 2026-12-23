/********************************************************************\
 * gnc-se-sql.cpp -- GnuCash SE: the processing history in SQL      *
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

#include <config.h>

#include <glib.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gnc-se.hpp>
#include <gnc-se-documents.hpp>
#include <gnc-se-records.hpp>
#include <qof.h>

#include "gnc-se-sql.h"
#include "gnc-sql-backend.hpp"
#include "gnc-sql-connection.hpp"
#include "gnc-sql-result.hpp"

static QofLogModule log_module = "gnc.backend.sql.se";

/* The type the object backend is registered under. It is not the type
 * of any QofInstance, so the backend is never asked to commit one. */
static const char* SE_HISTORY_TYPE = "gnc-se-history";
static const char* EVENTS_TABLE = "se_events";
static const char* WATCHED_TABLE = "se_watched";
static const char* DOCUMENTS_TABLE = "se_documents";
static const char* LINKS_TABLE = "se_document_links";
static const char* RECORDS_TABLE = "se_records";
static const int TABLE_VERSION = 1;

/* The tables are created with plain SQL: they need a column without a
 * length limit for the texts, which the column table entries of the
 * backend do not offer. The column names carry a prefix so that none of
 * them is a keyword in SQLite, PostgreSQL or MySQL. */
static const char* CREATE_EVENTS =
    "CREATE TABLE IF NOT EXISTS se_events ("
    "ev_number BIGINT PRIMARY KEY NOT NULL, "
    "ev_time BIGINT NOT NULL, "
    "ev_type VARCHAR(32) NOT NULL, "
    "ev_signature TEXT, "
    "ev_text TEXT, "
    "ev_hash VARCHAR(64) NOT NULL)";
static const char* CREATE_WATCHED =
    "CREATE TABLE IF NOT EXISTS se_watched ("
    "w_kind VARCHAR(32) NOT NULL, "
    "w_key VARCHAR(32) NOT NULL, "
    "w_state TEXT, "
    "w_text TEXT, "
    "PRIMARY KEY (w_kind, w_key))";

static const char* CREATE_DOCUMENTS =
    "CREATE TABLE IF NOT EXISTS se_documents ("
    "d_id VARCHAR(32) PRIMARY KEY NOT NULL, "
    "d_number BIGINT NOT NULL, "
    "d_name TEXT NOT NULL, "
    "d_kind VARCHAR(128) NOT NULL, "
    "d_size BIGINT NOT NULL, "
    "d_sha256 VARCHAR(64) NOT NULL, "
    "d_note TEXT, "
    "d_added BIGINT NOT NULL, "
    "d_added_by TEXT)";
static const char* CREATE_LINKS =
    "CREATE TABLE IF NOT EXISTS se_document_links ("
    "l_number BIGINT PRIMARY KEY NOT NULL, "
    "l_document VARCHAR(32) NOT NULL, "
    "l_trans VARCHAR(32) NOT NULL, "
    "l_linked BIGINT NOT NULL, "
    "l_linked_by TEXT, "
    "l_struck BIGINT NOT NULL, "
    "l_struck_by TEXT, "
    "l_reason TEXT)";
static const char* CREATE_RECORDS =
    "CREATE TABLE IF NOT EXISTS se_records ("
    "r_id VARCHAR(32) PRIMARY KEY NOT NULL, "
    "r_kind VARCHAR(32) NOT NULL, "
    "r_number BIGINT NOT NULL, "
    "r_owner VARCHAR(32), "
    "r_trans VARCHAR(32), "
    "r_body TEXT NOT NULL, "
    "r_sealed BIGINT NOT NULL, "
    "r_made BIGINT NOT NULL, "
    "r_made_by TEXT)";

/* The tables, in the order they are made. */
static const std::pair<const char*, const char*> TABLES[] {
    {EVENTS_TABLE, CREATE_EVENTS},
    {WATCHED_TABLE, CREATE_WATCHED},
    {DOCUMENTS_TABLE, CREATE_DOCUMENTS},
    {LINKS_TABLE, CREATE_LINKS},
    {RECORDS_TABLE, CREATE_RECORDS},
};

static const EntryVec no_columns;

namespace
{

/* What the stores below have in common: the database, for as long
 * as the backend is there. */
class SqlTables
{
public:
    explicit SqlTables (GncSqlBackend* sql_be) : m_sql_be {sql_be} {}

    /* Whether changes go to the tables as they happen. They do not while
     * a book is being saved to a new database: the tables do not exist
     * until write_all() has made them. */
    void set_writing (bool writing) { m_writing = writing; }
    GncSqlBackend* backend () const { return m_sql_be; }
    void detach ()
    {
        m_sql_be = nullptr;
        m_writing = false;
    }

protected:
    /* The backend hands out its results as plain pointers that the
     * caller owns. */
    std::unique_ptr<GncSqlResult> select (const std::string& sql) const
    {
        if (!m_sql_be)
            return nullptr;
        auto statement {m_sql_be->create_statement_from_sql (sql)};
        return std::unique_ptr<GncSqlResult> {
            statement ? m_sql_be->execute_select_statement (statement)
                      : nullptr};
    }

    bool execute (const std::string& sql) const
    {
        if (!m_sql_be)
            return false;
        auto statement {m_sql_be->create_statement_from_sql (sql)};
        if (!statement || m_sql_be->execute_nonselect_statement (statement) < 0)
        {
            /* Not the statement: it has names and texts of the books. */
            PERR ("Could not store what GnuCash SE keeps (%s).",
                  sql.substr (0, sql.find_first_of ("('")).c_str ());
            return false;
        }
        return true;
    }

    std::string quote (const std::string& text) const
    {
        return m_sql_be->quote_string (text);
    }

    GncSqlBackend* m_sql_be;
    bool m_writing {false};
};

/* The history in memory, written to the tables as it changes. Reading
 * never goes to the database: the history is small next to the book,
 * and the whole book is in memory too. */
class SqlHistoryStore : public GncSeHistoryStore, public SqlTables
{
public:
    using SqlTables::SqlTables;

    std::vector<GncSeStoredEvent> events () const override { return m_events; }

    std::optional<GncSeStoredEvent> event (int64_t number) const override
    {
        /* The numbers are normally 1, 2, 3, ... without gaps. */
        if (number >= 1 && static_cast<size_t> (number) <= m_events.size () &&
            m_events[static_cast<size_t> (number) - 1].event.number == number)
            return m_events[static_cast<size_t> (number) - 1];
        auto found {std::find_if (m_events.begin (), m_events.end (),
                                  [number] (const GncSeStoredEvent& stored)
                                  { return stored.event.number == number; })};
        if (found == m_events.end ())
            return std::nullopt;
        return *found;
    }

    void append (const GncSeStoredEvent& stored) override
    {
        m_events.push_back (stored);
        if (m_writing)
            insert_event (stored);
    }

    std::optional<GncSeWatched> watched (const std::string& kind,
                                         const std::string& key) const override
    {
        auto found {m_watched.find ({kind, key})};
        if (found == m_watched.end ())
            return std::nullopt;
        return found->second;
    }

    void set_watched (const std::string& kind, const std::string& key,
                      const GncSeWatched& watched) override
    {
        auto [iter, inserted] = m_watched.insert_or_assign ({kind, key}, watched);
        if (!m_writing)
            return;
        if (!inserted)
            delete_watched (kind, key);
        insert_watched (kind, key, watched);
    }

    void erase_watched (const std::string& kind,
                        const std::string& key) override
    {
        if (m_watched.erase ({kind, key}) && m_writing)
            delete_watched (kind, key);
    }

    std::vector<std::string> watched_keys (const std::string& kind) const override
    {
        std::vector<std::string> keys;
        for (const auto& [id, watched] : m_watched)
            if (id.first == kind)
                keys.push_back (id.second);
        return keys; /* The map is ordered, so the keys are. */
    }

    bool begin () override
    {
        return m_sql_be && m_sql_be->begin_transaction ();
    }
    bool commit () override
    {
        return m_sql_be && m_sql_be->commit_transaction ();
    }
    bool rollback () override
    {
        return m_sql_be && m_sql_be->rollback_transaction ();
    }

    /* Fills the store from the tables. */
    bool read_all ()
    {
        m_events.clear ();
        m_watched.clear ();
        auto events {select (std::string {"SELECT * FROM "} + EVENTS_TABLE +
                             " ORDER BY ev_number")};
        if (!events)
            return false;
        for (auto row : *events)
        {
            auto number {row.get_int_at_col ("ev_number")};
            auto time {row.get_int_at_col ("ev_time")};
            if (!number || !time)
                continue;
            m_events.push_back (
                {{*number, *time, row.get_string_at_col ("ev_type").value_or (""),
                  row.get_string_at_col ("ev_signature").value_or (""),
                  row.get_string_at_col ("ev_text").value_or ("")},
                 row.get_string_at_col ("ev_hash").value_or ("")});
        }
        auto watched {select (std::string {"SELECT * FROM "} + WATCHED_TABLE)};
        if (!watched)
            return false;
        for (auto row : *watched)
        {
            auto kind {row.get_string_at_col ("w_kind")};
            auto key {row.get_string_at_col ("w_key")};
            if (!kind || !key)
                continue;
            m_watched[{*kind, *key}] = {
                row.get_string_at_col ("w_state").value_or (""),
                row.get_string_at_col ("w_text").value_or ("")};
        }
        return true;
    }

    /* Replaces what the tables hold with what the store holds. */
    bool write_all ()
    {
        bool ok {execute (std::string {"DELETE FROM "} + EVENTS_TABLE) &&
                 execute (std::string {"DELETE FROM "} + WATCHED_TABLE)};
        for (const auto& stored : m_events)
            ok = ok && insert_event (stored);
        for (const auto& [id, watched] : m_watched)
            ok = ok && insert_watched (id.first, id.second, watched);
        return ok;
    }

private:
    bool insert_event (const GncSeStoredEvent& stored) const
    {
        if (!m_sql_be)
            return false;
        return execute (
            std::string {"INSERT INTO "} + EVENTS_TABLE +
            " (ev_number, ev_time, ev_type, ev_signature, ev_text, ev_hash) "
            "VALUES (" +
            std::to_string (stored.event.number) + ", " +
            std::to_string (stored.event.time) + ", " +
            quote (stored.event.type) + ", " + quote (stored.event.signature) +
            ", " + quote (stored.event.text) + ", " + quote (stored.hash) + ")");
    }

    bool insert_watched (const std::string& kind, const std::string& key,
                         const GncSeWatched& watched) const
    {
        if (!m_sql_be)
            return false;
        return execute (std::string {"INSERT INTO "} + WATCHED_TABLE +
                        " (w_kind, w_key, w_state, w_text) VALUES (" +
                        quote (kind) + ", " + quote (key) + ", " +
                        quote (watched.state) + ", " + quote (watched.text) +
                        ")");
    }

    bool delete_watched (const std::string& kind, const std::string& key) const
    {
        if (!m_sql_be)
            return false;
        return execute (std::string {"DELETE FROM "} + WATCHED_TABLE +
                        " WHERE w_kind = " + quote (kind) + " AND w_key = " +
                        quote (key));
    }

    std::vector<GncSeStoredEvent> m_events;
    std::map<std::pair<std::string, std::string>, GncSeWatched> m_watched;
};

/* The same for the supporting documents. */
class SqlDocumentStore : public GncSeDocumentStore, public SqlTables
{
public:
    using SqlTables::SqlTables;

    bool read_all ()
    {
        empty ();
        auto documents {select (std::string {"SELECT * FROM "} + DOCUMENTS_TABLE)};
        auto links {select (std::string {"SELECT * FROM "} + LINKS_TABLE)};
        if (!documents || !links)
            return false;
        auto text {[] (GncSqlRow& row, const char* column)
                   { return row.get_string_at_col (column).value_or (""); }};
        auto number {[] (GncSqlRow& row, const char* column)
                     { return row.get_int_at_col (column).value_or (0); }};
        for (auto row : *documents)
            fill (GncSeDocument {
                text (row, "d_id"), number (row, "d_number"), text (row, "d_name"),
                text (row, "d_kind"), number (row, "d_size"),
                text (row, "d_sha256"), text (row, "d_note"),
                number (row, "d_added"), text (row, "d_added_by")});
        for (auto row : *links)
            fill (GncSeDocumentLink {
                number (row, "l_number"), text (row, "l_document"),
                text (row, "l_trans"), number (row, "l_linked"),
                text (row, "l_linked_by"), number (row, "l_struck"),
                text (row, "l_struck_by"), text (row, "l_reason")});
        return true;
    }

    bool write_all ()
    {
        bool ok {execute (std::string {"DELETE FROM "} + DOCUMENTS_TABLE) &&
                 execute (std::string {"DELETE FROM "} + LINKS_TABLE)};
        for (const auto& [id, document] : documents ())
            ok = ok && insert (document);
        for (const auto& [number, link] : links ())
            ok = ok && insert (link);
        return ok;
    }

private:
    void save (const GncSeDocument& document, bool is_new) override
    {
        if (!m_writing)
            return;
        if (!is_new)
            drop_document (document);
        insert (document);
    }
    void save (const GncSeDocumentLink& link, bool is_new) override
    {
        if (!m_writing)
            return;
        if (!is_new)
            drop_link (link);
        insert (link);
    }
    void drop_document (const GncSeDocument& document) override
    {
        if (m_writing)
            execute (std::string {"DELETE FROM "} + DOCUMENTS_TABLE +
                     " WHERE d_id = " + quote (document.id));
    }
    void drop_link (const GncSeDocumentLink& link) override
    {
        if (m_writing)
            execute (std::string {"DELETE FROM "} + LINKS_TABLE +
                     " WHERE l_number = " + std::to_string (link.number));
    }

    bool insert (const GncSeDocument& d) const
    {
        return m_sql_be &&
            execute (std::string {"INSERT INTO "} + DOCUMENTS_TABLE +
                     " (d_id, d_number, d_name, d_kind, d_size, d_sha256, "
                     "d_note, d_added, d_added_by) VALUES (" +
                     quote (d.id) + ", " + std::to_string (d.number) + ", " +
                     quote (d.name) + ", " + quote (d.kind) + ", " +
                     std::to_string (d.size) + ", " + quote (d.sha256) + ", " +
                     quote (d.note) + ", " + std::to_string (d.added) + ", " +
                     quote (d.added_by) + ")");
    }
    bool insert (const GncSeDocumentLink& l) const
    {
        return m_sql_be &&
            execute (std::string {"INSERT INTO "} + LINKS_TABLE +
                     " (l_number, l_document, l_trans, l_linked, l_linked_by, "
                     "l_struck, l_struck_by, l_reason) VALUES (" +
                     std::to_string (l.number) + ", " + quote (l.document) +
                     ", " + quote (l.trans) + ", " + std::to_string (l.linked) +
                     ", " + quote (l.linked_by) + ", " +
                     std::to_string (l.struck) + ", " + quote (l.struck_by) +
                     ", " + quote (l.reason) + ")");
    }
};

/* The same for the business records. */
class SqlRecordStore : public GncSeRecordStore, public SqlTables
{
public:
    using SqlTables::SqlTables;

    bool read_all ()
    {
        empty ();
        auto rows {select (std::string {"SELECT * FROM "} + RECORDS_TABLE)};
        if (!rows)
            return false;
        auto text {[] (GncSqlRow& row, const char* column)
                   { return row.get_string_at_col (column).value_or (""); }};
        auto number {[] (GncSqlRow& row, const char* column)
                     { return row.get_int_at_col (column).value_or (0); }};
        for (auto row : *rows)
            fill (GncSeRecord {
                text (row, "r_id"), text (row, "r_kind"), number (row, "r_number"),
                text (row, "r_owner"), text (row, "r_trans"),
                text (row, "r_body"), number (row, "r_sealed") != 0,
                number (row, "r_made"), text (row, "r_made_by")});
        return true;
    }

    bool write_all ()
    {
        bool ok {execute (std::string {"DELETE FROM "} + RECORDS_TABLE)};
        for (const auto& [id, record] : records ())
            ok = ok && insert (record);
        return ok;
    }

private:
    void save (const GncSeRecord& record, bool is_new) override
    {
        if (!m_writing)
            return;
        if (!is_new)
            drop (record);
        insert (record);
    }
    void drop (const GncSeRecord& record) override
    {
        if (m_writing)
            execute (std::string {"DELETE FROM "} + RECORDS_TABLE +
                     " WHERE r_id = " + quote (record.id));
    }

    bool insert (const GncSeRecord& r) const
    {
        return m_sql_be &&
            execute (std::string {"INSERT INTO "} + RECORDS_TABLE +
                     " (r_id, r_kind, r_number, r_owner, r_trans, r_body, "
                     "r_sealed, r_made, r_made_by) VALUES (" +
                     quote (r.id) + ", " + quote (r.kind) + ", " +
                     std::to_string (r.number) + ", " + quote (r.owner) + ", " +
                     quote (r.trans) + ", " + quote (r.body) + ", " +
                     (r.sealed ? "1" : "0") + ", " + std::to_string (r.made) +
                     ", " + quote (r.made_by) + ")");
    }
};

/* The book's store, if it is one of ours and belongs to this backend. */
std::shared_ptr<SqlHistoryStore>
our_store (GncSqlBackend* sql_be, QofBook* book)
{
    if (!book)
        return nullptr;
    auto store {std::dynamic_pointer_cast<SqlHistoryStore> (
        gnc_se_book_get_history_store (book))};
    return store && store->backend () == sql_be ? store : nullptr;
}

std::shared_ptr<SqlDocumentStore>
our_documents (GncSqlBackend* sql_be, QofBook* book)
{
    if (!book)
        return nullptr;
    auto store {std::dynamic_pointer_cast<SqlDocumentStore> (
        gnc_se_book_get_document_store (book))};
    return store && store->backend () == sql_be ? store : nullptr;
}

std::shared_ptr<SqlRecordStore>
our_records (GncSqlBackend* sql_be, QofBook* book)
{
    if (!book)
        return nullptr;
    auto store {std::dynamic_pointer_cast<SqlRecordStore> (
        gnc_se_book_get_record_store (book))};
    return store && store->backend () == sql_be ? store : nullptr;
}

/* Lets the backend's object backend know the stores, so that they stop
 * writing when the backend goes away. The book may outlive it. */
template <typename Store> void
remember (GncSqlBackend* sql_be, const std::shared_ptr<Store>& store)
{
    if (auto backend {std::dynamic_pointer_cast<GncSqlSeHistoryBackend> (
            sql_be->get_object_backend (SE_HISTORY_TYPE))})
        backend->set_store (store);
}

} // namespace

GncSqlSeHistoryBackend::GncSqlSeHistoryBackend ()
    : GncSqlObjectBackend (TABLE_VERSION, SE_HISTORY_TYPE, EVENTS_TABLE,
                           no_columns)
{
}

GncSqlSeHistoryBackend::~GncSqlSeHistoryBackend ()
{
    if (auto store {std::dynamic_pointer_cast<SqlHistoryStore> (m_store.lock ())})
        store->detach ();
    if (auto store {std::dynamic_pointer_cast<SqlDocumentStore> (m_documents.lock ())})
        store->detach ();
    if (auto store {std::dynamic_pointer_cast<SqlRecordStore> (m_records.lock ())})
        store->detach ();
}

void
GncSqlSeHistoryBackend::create_tables (GncSqlBackend* sql_be)
{
    g_return_if_fail (sql_be != nullptr);
    for (auto [table, create] : TABLES)
    {
        if (sql_be->get_table_version (table) != 0)
            continue;
        auto statement {sql_be->create_statement_from_sql (create)};
        if (!statement || sql_be->execute_nonselect_statement (statement) < 0)
        {
            PERR ("Could not create the table %s", table);
            continue;
        }
        sql_be->set_table_version (table, TABLE_VERSION);
    }
}

void
GncSqlSeHistoryBackend::load_all (GncSqlBackend* sql_be)
{
    g_return_if_fail (sql_be != nullptr);
    auto book {sql_be->book ()};
    if (!book)
        return;
    /* A database that GnuCash SE has not saved to has no tables. It
     * gets them now, unless it is only being read; then the book keeps
     * whatever history it has in its slots. */
    auto complete {[sql_be]
                   {
                       return std::all_of (std::begin (TABLES), std::end (TABLES),
                                           [sql_be] (const auto& table)
                                           {
                                               return sql_be->get_table_version (
                                                   table.first) != 0;
                                           });
                   }};
    if (!complete ())
    {
        if (qof_book_is_readonly (book))
            return;
        create_tables (sql_be);
        if (!complete ())
            return;
    }
    auto store {std::make_shared<SqlHistoryStore> (sql_be)};
    if (!store->read_all ())
        return;
    auto documents {std::make_shared<SqlDocumentStore> (sql_be)};
    if (!documents->read_all ())
        return;
    auto records {std::make_shared<SqlRecordStore> (sql_be)};
    if (!records->read_all ())
        return;
    store->set_writing (true);
    remember (sql_be, store);
    gnc_se_book_set_history_store (book, store);
    documents->set_writing (true);
    remember (sql_be, documents);
    gnc_se_book_set_document_store (book, documents);
    records->set_writing (true);
    remember (sql_be, records);
    gnc_se_book_set_record_store (book, records);
}

bool
GncSqlSeHistoryBackend::write (GncSqlBackend* sql_be)
{
    g_return_val_if_fail (sql_be != nullptr, false);
    auto store {our_store (sql_be, sql_be->book ())};
    if (!store)
        return true;
    auto ok {store->write_all ()};
    store->set_writing (ok);
    if (auto documents {our_documents (sql_be, sql_be->book ())})
    {
        auto written {documents->write_all ()};
        documents->set_writing (written);
        ok = ok && written;
    }
    if (auto records {our_records (sql_be, sql_be->book ())})
    {
        auto written {records->write_all ()};
        records->set_writing (written);
        ok = ok && written;
    }
    return ok;
}

void
gnc_sql_se_before_sync (GncSqlBackend* sql_be, QofBook* book)
{
    g_return_if_fail (sql_be != nullptr && book != nullptr);
    auto store {our_store (sql_be, book)};
    if (!store)
    {
        /* The history moves from the book's slots (or from the store of
         * another backend, by way of the slots) into a store of ours. */
        gnc_se_history_to_book (book);
        store = std::make_shared<SqlHistoryStore> (sql_be);
        remember (sql_be, store);
        gnc_se_book_set_history_store (book, store);
    }
    auto documents {our_documents (sql_be, book)};
    if (!documents)
    {
        gnc_se_documents_to_book (book);
        documents = std::make_shared<SqlDocumentStore> (sql_be);
        remember (sql_be, documents);
        gnc_se_book_set_document_store (book, documents);
    }
    auto records {our_records (sql_be, book)};
    if (!records)
    {
        gnc_se_records_to_book (book);
        records = std::make_shared<SqlRecordStore> (sql_be);
        remember (sql_be, records);
        gnc_se_book_set_record_store (book, records);
    }
    /* Nothing is written until write() has the new tables to write to. */
    store->set_writing (false);
    documents->set_writing (false);
    records->set_writing (false);
}
