// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/** @file database.cpp
 *  @brief The control database in SQLite and in PostgreSQL.
 *
 *  The store's SQL is that of SQLite. What PostgreSQL wants otherwise is
 *  little, and is put right here as text: the numbers of the parameters,
 *  the types of a schema, one aggregate. What could not be put right as
 *  text is written in the store so that both take it.
 */

#include "database.hpp"

#include <libpq-fe.h>
#include <sqlite3.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <optional>

namespace gcse::gateway
{

namespace
{

const char* const prefix {"postgres:"};

bool
plain_name (const std::string& name)
{
    return !name.empty () && name.size () <= 63 &&
        std::all_of (name.begin (), name.end (), [] (char c)
                     { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::string
trimmed (std::string text)
{
    while (!text.empty () && (text.back () == '\n' || text.back () == ' '))
        text.pop_back ();
    return text;
}

/* ------------------------------------------------------------------ */
/* SQLite */

class SqliteDatabase;

class SqliteRunning : public Running
{
public:
    SqliteRunning (sqlite3* db, const char* sql) : m_db {db}
    {
        if (sqlite3_prepare_v2 (db, sql, -1, &m_statement, nullptr) != SQLITE_OK)
            throw DatabaseError {std::string {"prepare: "} + sqlite3_errmsg (db)};
    }
    ~SqliteRunning () override { sqlite3_finalize (m_statement); }

    void text (const std::string& value) override
    {
        sqlite3_bind_text (m_statement, ++m_bound, value.data (),
                           static_cast<int> (value.size ()), SQLITE_TRANSIENT);
    }
    void integer (int64_t value) override
    {
        sqlite3_bind_int64 (m_statement, ++m_bound, value);
    }
    void null () override { sqlite3_bind_null (m_statement, ++m_bound); }

    bool step () override
    {
        auto result {sqlite3_step (m_statement)};
        if (result == SQLITE_ROW)
            return true;
        if (result == SQLITE_DONE)
            return false;
        throw DatabaseError {std::string {"step: "} + sqlite3_errmsg (m_db)};
    }

    std::string column_text (int index) const override
    {
        auto text {sqlite3_column_text (m_statement, index)};
        return text ? std::string {reinterpret_cast<const char*> (text),
                                   static_cast<size_t> (
                                       sqlite3_column_bytes (m_statement, index))}
                    : std::string {};
    }
    int64_t column_integer (int index) const override
    {
        return sqlite3_column_int64 (m_statement, index);
    }
    bool column_is_null (int index) const override
    {
        return sqlite3_column_type (m_statement, index) == SQLITE_NULL;
    }
    Kind column_kind (int index) const override
    {
        auto type {sqlite3_column_type (m_statement, index)};
        return type == SQLITE_NULL ? Kind::null
            : type == SQLITE_INTEGER ? Kind::integer
            : Kind::text;
    }
    int columns () const override { return sqlite3_column_count (m_statement); }
    std::string column_name (int index) const override
    {
        auto name {sqlite3_column_name (m_statement, index)};
        return name ? name : "";
    }

private:
    sqlite3* m_db;
    sqlite3_stmt* m_statement = nullptr;
    int m_bound = 0;
};

class SqliteDatabase : public Database
{
public:
    /* Open the file, which is this user's alone, and set the connection
     * up: what is committed is on the disk, and a process that finds the
     * database taken waits a while for it. */
    SqliteDatabase (const std::string& path, bool create)
    {
        int flags {SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOFOLLOW |
                   (create ? SQLITE_OPEN_CREATE : 0)};
        if (sqlite3_open_v2 (path.c_str (), &m_db, flags, nullptr) != SQLITE_OK)
        {
            std::string what {m_db ? sqlite3_errmsg (m_db) : "out of memory"};
            sqlite3_close (m_db);
            throw DatabaseError {path + ": " + what};
        }
        ::chmod (path.c_str (), 0600);
        sqlite3_busy_timeout (m_db, 5000);
        try
        {
            execute ("PRAGMA journal_mode = WAL");
            execute ("PRAGMA synchronous = FULL");
            execute ("PRAGMA foreign_keys = ON");
            execute ("PRAGMA trusted_schema = OFF");
        }
        catch (...)
        {
            sqlite3_close (m_db);
            throw;
        }
    }
    ~SqliteDatabase () override { sqlite3_close (m_db); }

    const char* kind () const override { return "sqlite"; }

    std::unique_ptr<Running> prepare (const char* sql) override
    {
        return std::make_unique<SqliteRunning> (m_db, sql);
    }

    void execute (const char* sql) override
    {
        char* message = nullptr;
        if (sqlite3_exec (m_db, sql, nullptr, nullptr, &message) != SQLITE_OK)
        {
            std::string what {message ? message : "unknown"};
            sqlite3_free (message);
            throw DatabaseError {"exec: " + what};
        }
    }

    void begin () override { execute ("BEGIN IMMEDIATE"); }
    bool in_transaction () const override { return sqlite3_get_autocommit (m_db) == 0; }
    int64_t changes () const override { return sqlite3_changes (m_db); }

    int version () override
    {
        SqliteRunning statement {m_db, "PRAGMA user_version"};
        return statement.step () ? static_cast<int> (statement.column_integer (0)) : 0;
    }
    void set_version (int version) override
    {
        execute (("PRAGMA user_version = " + std::to_string (version)).c_str ());
    }

    /* A table that numbers its rows keeps the highest number it has had. */
    void numbers_given (const std::string&, const std::string&) override {}

private:
    sqlite3* m_db = nullptr;
};

/* ------------------------------------------------------------------ */
/* PostgreSQL */

/* The types that libpq names by number. */
constexpr Oid oid_bool = 16, oid_int8 = 20, oid_int2 = 21, oid_int4 = 23, oid_text = 25;

/* Writers wait for each other on this, a lock of the database that a
 * transaction holds to its end: what SQLite does with the whole file. */
constexpr const char* take_the_writers_lock {
    "SELECT pg_advisory_xact_lock (7453010381)"};

void
quiet (void*, const char*)
{
}

class PostgresDatabase;

class PostgresRunning : public Running
{
public:
    PostgresRunning (PostgresDatabase& database, std::string sql)
        : m_database {database}, m_sql {std::move (sql)}
    {
    }
    ~PostgresRunning () override { PQclear (m_result); }

    void text (const std::string& value) override
    {
        /* Text has no byte of zero in PostgreSQL; what is after one is not
         * stored in SQLite's text either when it is read back as a string. */
        m_values.emplace_back (value.c_str ());
        m_types.push_back (oid_text);
    }
    void integer (int64_t value) override
    {
        m_values.emplace_back (std::to_string (value));
        m_types.push_back (oid_int8);
    }
    void null () override
    {
        m_values.emplace_back (std::nullopt);
        m_types.push_back (0);
    }

    bool step () override;

    std::string column_text (int index) const override
    {
        if (!there (index) || PQgetisnull (m_result, m_row, index))
            return {};
        return std::string {PQgetvalue (m_result, m_row, index),
                            static_cast<size_t> (PQgetlength (m_result, m_row, index))};
    }
    int64_t column_integer (int index) const override
    {
        if (!there (index) || PQgetisnull (m_result, m_row, index))
            return 0;
        auto value {PQgetvalue (m_result, m_row, index)};
        if (PQftype (m_result, index) == oid_bool)
            return value[0] == 't' ? 1 : 0;
        return std::strtoll (value, nullptr, 10);
    }
    bool column_is_null (int index) const override
    {
        return !there (index) || PQgetisnull (m_result, m_row, index);
    }
    Kind column_kind (int index) const override
    {
        if (column_is_null (index))
            return Kind::null;
        auto type {PQftype (m_result, index)};
        return type == oid_bool || type == oid_int8 || type == oid_int4 ||
                type == oid_int2
            ? Kind::integer
            : Kind::text;
    }
    int columns () const override { return m_result ? PQnfields (m_result) : 0; }
    std::string column_name (int index) const override
    {
        auto name {m_result ? PQfname (m_result, index) : nullptr};
        return name ? name : "";
    }

private:
    bool there (int index) const
    {
        return m_result && m_row >= 0 && m_row < m_rows && index >= 0 &&
            index < PQnfields (m_result);
    }

    PostgresDatabase& m_database;
    std::string m_sql;
    std::vector<std::optional<std::string>> m_values;
    std::vector<Oid> m_types;
    PGresult* m_result = nullptr;
    int m_row = -1;
    int m_rows = 0;
};

class PostgresDatabase : public Database
{
public:
    explicit PostgresDatabase (const std::string& where)
        : m_conninfo {where.rfind ("postgres://", 0) == 0 ||
                              where.rfind ("postgresql://", 0) == 0
                          ? where
                          : where.substr (std::strlen (prefix))}
    {
        m_connection = PQconnectdb (m_conninfo.c_str ());
        if (!m_connection || PQstatus (m_connection) != CONNECTION_OK)
        {
            auto what {why ()};
            PQfinish (m_connection);
            throw DatabaseError {"the database server: " + what};
        }
        try
        {
            settle ();
        }
        catch (...)
        {
            PQfinish (m_connection);
            throw;
        }
    }
    ~PostgresDatabase () override { PQfinish (m_connection); }

    const char* kind () const override { return "postgres"; }

    std::unique_ptr<Running> prepare (const char* sql) override
    {
        return std::make_unique<PostgresRunning> (*this, statement_for_postgres (sql));
    }

    void execute (const char* sql) override
    {
        std::string text {sql};
        if (text == "COMMIT" || text == "ROLLBACK")
        {
            /* Whatever becomes of it, the transaction is over: the server
             * undoes one that it could not keep, and one whose connection
             * is gone. */
            m_begun = false;
            simple (text);
            return;
        }
        simple (schema_for_postgres (text));
    }

    void begin () override
    {
        simple ("BEGIN");
        m_begun = true;
        try
        {
            simple (take_the_writers_lock);
        }
        catch (...)
        {
            m_begun = false;
            PQclear (PQexec (m_connection, "ROLLBACK"));
            throw;
        }
    }
    bool in_transaction () const override { return m_begun; }
    int64_t changes () const override { return m_changes; }

    int version () override
    {
        auto there {run ("SELECT to_regclass ('gcse_schema_version') IS NOT NULL", {}, {})};
        bool is {PQntuples (there) == 1 && PQgetvalue (there, 0, 0)[0] == 't'};
        PQclear (there);
        if (!is)
            return 0;
        auto asked {run ("SELECT version FROM gcse_schema_version", {}, {})};
        int version {PQntuples (asked) == 1 ? std::atoi (PQgetvalue (asked, 0, 0)) : 0};
        PQclear (asked);
        return version;
    }
    void set_version (int version) override
    {
        simple ("CREATE TABLE IF NOT EXISTS gcse_schema_version (version BIGINT NOT NULL)");
        simple ("DELETE FROM gcse_schema_version");
        simple ("INSERT INTO gcse_schema_version (version) VALUES (" +
                std::to_string (version) + ")");
    }

    void numbers_given (const std::string& table, const std::string& column) override
    {
        if (!plain_name (table) || !plain_name (column))
            throw DatabaseError {"no table is named " + table + "." + column};
        simple ("SELECT setval (pg_get_serial_sequence ('" + table + "', '" + column +
                "'), GREATEST ((SELECT COALESCE (MAX (" + column + "), 0) FROM " + table +
                "), 1), (SELECT COUNT (*) > 0 FROM " + table + "))");
    }

    /* Run one statement with its parameters. A connection that was lost
     * while nothing was begun is made again, once: the server was started
     * anew, and the gateway goes on. */
    PGresult* run (const std::string& sql, const std::vector<std::optional<std::string>>& values,
                   const std::vector<Oid>& types)
    {
        Alone alone {m_in_use};
        std::vector<const char*> pointers;
        pointers.reserve (values.size ());
        for (const auto& value : values)
            pointers.push_back (value ? value->c_str () : nullptr);
        for (int attempt {0};; ++attempt)
        {
            if (PQstatus (m_connection) != CONNECTION_OK && !m_begun)
                again ();
            auto result {PQexecParams (m_connection, sql.c_str (),
                                       static_cast<int> (values.size ()),
                                       types.empty () ? nullptr : types.data (),
                                       pointers.empty () ? nullptr : pointers.data (),
                                       nullptr, nullptr, 0)};
            auto status {result ? PQresultStatus (result) : PGRES_FATAL_ERROR};
            if (status == PGRES_TUPLES_OK || status == PGRES_COMMAND_OK)
            {
                noted (result);
                return result;
            }
            auto what {result ? trimmed (PQresultErrorMessage (result)) : why ()};
            if (what.empty ())
                what = why ();
            PQclear (result);
            if (attempt == 0 && PQstatus (m_connection) != CONNECTION_OK && !m_begun)
                continue;
            throw DatabaseError {"the database server: " + what};
        }
    }

private:
    std::string why () const
    {
        return trimmed (m_connection ? PQerrorMessage (m_connection) : "out of memory");
    }

    /* What a connection is told when it is new. A transaction that waits
     * for another gives up after a while, as with SQLite. */
    void settle ()
    {
        PQsetNoticeProcessor (m_connection, quiet, nullptr);
        for (const char* setting :
             {"SET client_min_messages = warning", "SET client_encoding = 'UTF8'",
              "SET standard_conforming_strings = on", "SET TIME ZONE 'UTC'",
              "SET lock_timeout = '5s'"})
        {
            auto result {PQexec (m_connection, setting)};
            bool ok {result && PQresultStatus (result) == PGRES_COMMAND_OK};
            auto what {ok ? std::string {} : why ()};
            PQclear (result);
            if (!ok)
                throw DatabaseError {"the database server: " + what};
        }
    }

    void again ()
    {
        PQreset (m_connection);
        if (PQstatus (m_connection) != CONNECTION_OK)
            throw DatabaseError {"the database server: " + why ()};
        settle ();
    }

    /* Statements without parameters, one after the other. */
    void simple (const std::string& sql)
    {
        Alone alone {m_in_use};
        if (PQstatus (m_connection) != CONNECTION_OK && !m_begun)
            again ();
        auto result {PQexec (m_connection, sql.c_str ())};
        auto status {result ? PQresultStatus (result) : PGRES_FATAL_ERROR};
        if (status == PGRES_TUPLES_OK || status == PGRES_COMMAND_OK)
        {
            PQclear (result);
            return;
        }
        auto what {result ? trimmed (PQresultErrorMessage (result)) : why ()};
        if (what.empty ())
            what = why ();
        PQclear (result);
        throw DatabaseError {"the database server: " + what};
    }

    /* Rows that an INSERT, UPDATE or DELETE changed: a SELECT leaves the
     * number as it was, as in SQLite. */
    void noted (PGresult* result)
    {
        std::string command {PQcmdStatus (result)};
        if (command.rfind ("INSERT", 0) == 0 || command.rfind ("UPDATE", 0) == 0 ||
            command.rfind ("DELETE", 0) == 0)
            m_changes = std::atoll (PQcmdTuples (result));
    }

    /* A connection of libpq is one thread's at a time: two that ask at
     * once each wait for the other's answer, for ever. That would be a
     * fault of this program, and is said instead of waited for. */
    struct Alone
    {
        explicit Alone (std::atomic<bool>& in_use) : m_in_use {in_use}
        {
            if (m_in_use.exchange (true))
                throw DatabaseError {
                    "the connection to the database is used by two threads at once"};
        }
        ~Alone () { m_in_use = false; }
        Alone (const Alone&) = delete;
        Alone& operator= (const Alone&) = delete;
        std::atomic<bool>& m_in_use;
    };

    std::string m_conninfo;
    PGconn* m_connection = nullptr;
    bool m_begun = false;
    int64_t m_changes = 0;
    std::atomic<bool> m_in_use {false};
};

bool
PostgresRunning::step ()
{
    if (!m_result)
    {
        m_result = m_database.run (m_sql, m_values, m_types);
        m_rows = PQntuples (m_result);
    }
    return ++m_row < m_rows;
}

/* ------------------------------------------------------------------ */
/* The SQL of SQLite as PostgreSQL takes it */

bool
word_character (char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '_';
}

/* Where the text in quotation marks that begins at @a from ends: the
 * position after the closing mark. */
size_t
after_literal (const std::string& sql, size_t from)
{
    auto at {from + 1};
    while (at < sql.size ())
    {
        if (sql[at] == '\'')
        {
            if (at + 1 < sql.size () && sql[at + 1] == '\'')
            {
                at += 2;
                continue;
            }
            return at + 1;
        }
        ++at;
    }
    return sql.size ();
}

/* Replace a whole word outside quotation marks. */
std::string
with_word (const std::string& sql, const std::string& word, const std::string& other)
{
    std::string out;
    out.reserve (sql.size () + 64);
    size_t at {0};
    while (at < sql.size ())
    {
        if (sql[at] == '\'')
        {
            auto end {after_literal (sql, at)};
            out.append (sql, at, end - at);
            at = end;
            continue;
        }
        if (sql.compare (at, word.size (), word) == 0 &&
            (at == 0 || !word_character (sql[at - 1])) &&
            (at + word.size () >= sql.size () || !word_character (sql[at + word.size ()])))
        {
            out += other;
            at += word.size ();
            continue;
        }
        out += sql[at++];
    }
    return out;
}

/* The statements of a script, without the semicolons between them. */
std::vector<std::string>
statements_of (const std::string& sql)
{
    std::vector<std::string> found;
    std::string one;
    size_t at {0};
    auto keep {[&found, &one]
               {
                   auto first {one.find_first_not_of (" \t\r\n")};
                   if (first != std::string::npos)
                       found.push_back (one.substr (first));
                   one.clear ();
               }};
    while (at < sql.size ())
    {
        if (sql[at] == '\'')
        {
            auto end {after_literal (sql, at)};
            one.append (sql, at, end - at);
            at = end;
        }
        else if (sql[at] == ';')
        {
            keep ();
            ++at;
        }
        else
            one += sql[at++];
    }
    keep ();
    return found;
}

bool
begins_with (const std::string& text, const char* start)
{
    return text.rfind (start, 0) == 0;
}

} // namespace

std::string
statement_for_postgres (const std::string& sql)
{
    std::string out;
    out.reserve (sql.size () + 16);
    const std::string aggregate {"group_concat ("};
    size_t at {0};
    while (at < sql.size ())
    {
        if (sql[at] == '\'')
        {
            auto end {after_literal (sql, at)};
            out.append (sql, at, end - at);
            at = end;
            continue;
        }
        /* ?3 is $3. */
        if (sql[at] == '?' && at + 1 < sql.size () && sql[at + 1] >= '0' && sql[at + 1] <= '9')
        {
            out += '$';
            ++at;
            continue;
        }
        /* group_concat (X) is string_agg (X, ','). */
        if (sql.compare (at, aggregate.size (), aggregate) == 0 &&
            (at == 0 || !word_character (sql[at - 1])))
        {
            auto from {at + aggregate.size ()};
            auto end {from};
            for (int depth {1}; end < sql.size (); ++end)
            {
                if (sql[end] == '\'')
                {
                    end = after_literal (sql, end) - 1;
                    continue;
                }
                if (sql[end] == '(')
                    ++depth;
                else if (sql[end] == ')' && --depth == 0)
                    break;
            }
            out += "string_agg (" +
                statement_for_postgres (sql.substr (from, end - from)) + ", ',')";
            at = end < sql.size () ? end + 1 : end;
            continue;
        }
        out += sql[at++];
    }
    return out;
}

std::string
schema_for_postgres (const std::string& sql)
{
    std::string out;
    for (const auto& statement : statements_of (sql))
    {
        auto one {statement};
        bool table {begins_with (one, "CREATE TABLE ")};
        if (table || begins_with (one, "ALTER TABLE "))
        {
            /* A table that numbers its rows itself does so in its id; the
             * others get the number that SQLite gives every row, so that
             * "the order they were made in" is the same question in both. */
            bool numbered {one.find ("INTEGER PRIMARY KEY AUTOINCREMENT") !=
                           std::string::npos};
            one = with_word (one, "INTEGER PRIMARY KEY AUTOINCREMENT",
                             "BIGINT GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY");
            one = with_word (one, "INTEGER", "BIGINT");
            /* Text is compared byte by byte, as in SQLite. */
            one = with_word (one, "TEXT", "TEXT COLLATE \"C\"");
            /* SQLite is told to hold a column to its type; PostgreSQL
             * does nothing else. */
            if (table)
                one = with_word (one, "STRICT", "");
            auto open {one.find ('(')};
            if (table && !numbered && open != std::string::npos)
                one.insert (open + 1, " rowid BIGINT GENERATED ALWAYS AS IDENTITY,");
        }
        else
            one = statement_for_postgres (one);
        out += one + ";\n";
    }
    return out;
}

bool
is_postgres (const std::string& where)
{
    return where.rfind (prefix, 0) == 0 || where.rfind ("postgresql://", 0) == 0;
}

std::string
postgres_location (const std::string& host, int port, const std::string& user,
                   const std::string& password, const std::string& database)
{
    auto quoted {[] (const std::string& value)
                 {
                     std::string out {"'"};
                     for (char c : value)
                     {
                         if (c == '\'' || c == '\\')
                             out += '\\';
                         out += c;
                     }
                     return out + "'";
                 }};
    return std::string {prefix} + "host=" + quoted (host) + " port=" +
        quoted (std::to_string (port)) + " user=" + quoted (user) + " password=" +
        quoted (password) + " dbname=" + quoted (database) +
        " connect_timeout='10' application_name='gcse-gateway'";
}

std::string
shown (const std::string& where)
{
    if (!is_postgres (where))
        return where;
    auto conninfo {where.rfind ("postgres://", 0) == 0 || where.rfind ("postgresql://", 0) == 0
                       ? where
                       : where.substr (std::strlen (prefix))};
    std::string database, host;
    if (auto options {PQconninfoParse (conninfo.c_str (), nullptr)})
    {
        for (auto option {options}; option->keyword; ++option)
        {
            if (!option->val)
                continue;
            if (std::strcmp (option->keyword, "dbname") == 0)
                database = option->val;
            else if (std::strcmp (option->keyword, "host") == 0)
                host = option->val;
        }
        PQconninfoFree (options);
    }
    return "the PostgreSQL database " + (database.empty () ? "of the settings" : database) +
        (host.empty () ? std::string {} : " on " + host);
}

std::unique_ptr<Database>
Database::sqlite (const std::string& path, bool create)
{
    return std::make_unique<SqliteDatabase> (path, create);
}

std::unique_ptr<Database>
Database::postgres (const std::string& where)
{
    return std::make_unique<PostgresDatabase> (where);
}

std::unique_ptr<Database>
Database::open (const std::string& where, bool create)
{
    return is_postgres (where) ? postgres (where) : sqlite (where, create);
}

Transaction::Transaction (Database* database)
    : m_database {database}, m_inner {database->in_transaction ()}
{
    if (m_inner)
        m_database->execute ("SAVEPOINT inner_part");
    else
        m_database->begin ();
}

Transaction::~Transaction ()
{
    if (m_done)
        return;
    try
    {
        if (m_inner)
        {
            m_database->execute ("ROLLBACK TO inner_part");
            m_database->execute ("RELEASE inner_part");
        }
        else
            m_database->execute ("ROLLBACK");
    }
    catch (const DatabaseError&)
    {
        /* Undone by the database itself then: its connection is gone. */
    }
}

void
Transaction::commit ()
{
    m_database->execute (m_inner ? "RELEASE inner_part" : "COMMIT");
    m_done = true;
}

int64_t
copy_tables (Database& from, Database& to, const std::vector<std::string>& tables,
             const std::vector<std::string>& numbered)
{
    int64_t copied {0};
    for (const auto& table : tables)
    {
        if (!plain_name (table))
            throw DatabaseError {"no table is named " + table};
        /* In the order the rows were made: by the number that SQLite
         * gives every row, which PostgreSQL has as a column of the same
         * name or, for a table that numbers its rows itself, as its id. */
        bool own_numbers {std::find (numbered.begin (), numbered.end (), table) !=
                          numbered.end ()};
        bool by_rowid {!own_numbers || std::string {from.kind ()} == "sqlite"};
        Statement rows {&from, ("SELECT * FROM " + table + " ORDER BY " +
                                (by_rowid ? "rowid" : "id")).c_str ()};
        bool more {rows.step ()};
        std::vector<int> wanted;
        std::string columns, marks;
        for (int index {0}; index < rows.columns (); ++index)
        {
            auto name {rows.column_name (index)};
            if (name == "rowid")
                continue;
            if (!plain_name (name))
                throw DatabaseError {"the table " + table + " has a column named " + name};
            columns += (wanted.empty () ? "" : ", ") + name;
            marks += (wanted.empty () ? "?" : ", ?") + std::to_string (wanted.size () + 1);
            wanted.push_back (index);
        }
        if (wanted.empty ())
            throw DatabaseError {"the table " + table + " has no columns"};
        auto insert {"INSERT INTO " + table + " (" + columns + ") VALUES (" + marks + ")"};
        for (; more; more = rows.step ())
        {
            Statement row {&to, insert.c_str ()};
            for (int index : wanted)
            {
                switch (rows.column_kind (index))
                {
                case Kind::null:
                    row.null ();
                    break;
                case Kind::integer:
                    row.integer (rows.column_integer (index));
                    break;
                case Kind::text:
                    row.text (rows.column_text (index));
                    break;
                }
            }
            row.run ();
            ++copied;
        }
        /* A table that numbers its rows goes on after the highest. */
        if (own_numbers)
            to.numbers_given (table, "id");
    }
    return copied;
}

} // namespace gcse::gateway
