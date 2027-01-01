// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/** @file database.hpp
 *  @brief What the control database is kept in: SQLite or PostgreSQL behind
 *  one face. The store writes its SQL once, in the dialect of SQLite, and
 *  the PostgreSQL side turns what differs into its own.
 *  Design: docs/design/24-organisations-and-operation.md, section 4.
 */

#ifndef GCSE_GATEWAY_DATABASE_HPP
#define GCSE_GATEWAY_DATABASE_HPP

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace gcse::gateway
{

/** The database could not do what it was asked: the disk is full, the
 *  file is not a database, the server is gone, another process holds it
 *  for too long. Nothing that a request can put right, so it is thrown
 *  past the callers and answered as a failure of the server. What it says
 *  never has a password in it. */
struct DatabaseError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

/** Where a control database is: a file of SQLite, or a database on a
 *  PostgreSQL server. The text is either the path of the file or, after
 *  "postgres:", what libpq connects with (which may hold a password, and
 *  is therefore never shown). */
bool is_postgres (const std::string& where);

/** Where the database is, as it may be shown: the path, or the name of the
 *  database and the host, without who connects and with what. */
std::string shown (const std::string& where);

/** What libpq connects to a database with, as is_postgres() knows it. */
std::string postgres_location (const std::string& host, int port, const std::string& user,
                               const std::string& password, const std::string& database);

/** What a value of a row is. */
enum class Kind { null, integer, text };

/** One statement while it runs; what Statement hands its work to. */
class Running
{
public:
    virtual ~Running () = default;
    virtual void text (const std::string& value) = 0;
    virtual void integer (int64_t value) = 0;
    virtual void null () = 0;
    virtual bool step () = 0;
    virtual std::string column_text (int index) const = 0;
    virtual int64_t column_integer (int index) const = 0;
    virtual bool column_is_null (int index) const = 0;
    virtual Kind column_kind (int index) const = 0;
    virtual int columns () const = 0;
    virtual std::string column_name (int index) const = 0;
};

/** A connection to a control database. Used by one thread. */
class Database
{
public:
    virtual ~Database () = default;

    /** Open the file, which is this user's alone; with @a create, make it
     *  if it is not there. Throws DatabaseError. */
    static std::unique_ptr<Database> sqlite (const std::string& path, bool create);
    /** Connect to the database of a location. Throws DatabaseError. */
    static std::unique_ptr<Database> postgres (const std::string& where);
    /** Either, by what @a where is. */
    static std::unique_ptr<Database> open (const std::string& where, bool create);

    /** "sqlite" or "postgres". */
    virtual const char* kind () const = 0;

    /** A statement with numbered parameters (?1, ?2, …). */
    virtual std::unique_ptr<Running> prepare (const char* sql) = 0;
    /** Statements without parameters and without rows, one after the
     *  other: those of a schema, and the ends of a transaction. */
    virtual void execute (const char* sql) = 0;

    /** Begin a transaction that is taken for writing from its start, so
     *  that what it reads is what it writes over: two connections are
     *  never in one at the same time. */
    virtual void begin () = 0;
    virtual bool in_transaction () const = 0;
    /** How many rows the last statement that was run to its end changed. */
    virtual int64_t changes () const = 0;

    /** Which version of the schema the database has; 0 for an empty one. */
    virtual int version () = 0;
    virtual void set_version (int version) = 0;

    /** After rows were put in with the numbers that they had elsewhere:
     *  the next number that a table gives by itself is past them. */
    virtual void numbers_given (const std::string& table, const std::string& column) = 0;
};

/** One statement: prepared, bound, stepped and finished. */
class Statement
{
public:
    Statement (Database* database, const char* sql) : m_running {database->prepare (sql)} {}
    Statement (const Statement&) = delete;
    Statement& operator= (const Statement&) = delete;

    Statement& text (const std::string& value)
    {
        m_running->text (value);
        return *this;
    }
    Statement& integer (int64_t value)
    {
        m_running->integer (value);
        return *this;
    }
    Statement& null ()
    {
        m_running->null ();
        return *this;
    }
    /** The text, or NULL for an empty one. */
    Statement& text_or_null (const std::string& value)
    {
        return value.empty () ? null () : text (value);
    }

    /** True while there is a row to read. */
    bool step () { return m_running->step (); }
    void run () { step (); }

    std::string column_text (int index) const { return m_running->column_text (index); }
    int64_t column_integer (int index) const { return m_running->column_integer (index); }
    bool column_is_null (int index) const { return m_running->column_is_null (index); }
    Kind column_kind (int index) const { return m_running->column_kind (index); }
    int columns () const { return m_running->columns (); }
    std::string column_name (int index) const { return m_running->column_name (index); }

private:
    std::unique_ptr<Running> m_running;
};

/** A change is one transaction, taken for writing from its start. One
 *  that is begun inside another is a part of it: it is undone by itself if
 *  it is not committed, and kept only if the outer one is. */
class Transaction
{
public:
    explicit Transaction (Database* database);
    ~Transaction ();
    Transaction (const Transaction&) = delete;
    Transaction& operator= (const Transaction&) = delete;
    void commit ();

private:
    Database* m_database;
    bool m_inner;
    bool m_done = false;
};

/** The SQL of SQLite as PostgreSQL takes it: the statements of a schema
 *  (exposed for the tests). */
std::string schema_for_postgres (const std::string& sql);
/** Likewise a statement with parameters. */
std::string statement_for_postgres (const std::string& sql);

/** Copy every row of the tables named, in the order they are named, from
 *  one database to another that has the same tables and none of the rows.
 *  Columns are found by their names. @a numbered are the tables that number
 *  their rows themselves, in "id". Gives how many rows were copied. Throws
 *  DatabaseError. */
int64_t copy_tables (Database& from, Database& to, const std::vector<std::string>& tables,
                     const std::vector<std::string>& numbered);

} // namespace gcse::gateway

#endif
