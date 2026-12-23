/********************************************************************\
 * gnc-se-records.hpp -- GnuCash SE: business records              *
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

/** @file gnc-se-records.hpp
 *  @brief The business records of a book: its customers, suppliers and
 *  articles, its invoices, and what has been done with them.
 *
 * The engine keeps them for whoever uses the book, and does not read them:
 * the body of a record is the program's own text. What it knows is that a
 * record is either open, and may be changed and removed, or sealed. A
 * sealed record is accounting information: it stays as it is, has its
 * checksum in the processing history, may have a number in an unbroken
 * series, and may go with a transaction, which says so.
 *
 * Design: docs/design/16-invoices.md.
 */

#ifndef GNC_SE_RECORDS_HPP
#define GNC_SE_RECORDS_HPP

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <qof.h>
#include <Transaction.h>

#include "gnc-se.hpp"

struct GncSeRecord
{
    std::string id;       ///< 32 characters of 0-9 and a-f.
    std::string kind;     ///< a-z and hyphens, at most 32: "customer".
    int64_t number = 0;   ///< In the series of its kind, or 0 if it has none.
    std::string owner;    ///< The record that it belongs to, or empty.
    std::string trans;    ///< The GUID of its transaction as text, or empty.
    std::string body;
    bool sealed = false;
    time64 made = 0;      ///< When it was made; when it was sealed, if it is.
    std::string made_by;
};

/** Where the records are kept. All of them are in memory; what keeps them
 *  stored is told of each change as it happens. */
class GncSeRecordStore
{
public:
    virtual ~GncSeRecordStore () = default;

    const std::map<std::string, GncSeRecord>& records () const
    {
        return m_records;
    }
    const GncSeRecord* record (const std::string& id) const;
    /** The records of a kind, in the order they were made. */
    std::vector<const GncSeRecord*> of_kind (const std::string& kind) const;
    /** The records that belong to another one, in the order they were made. */
    std::vector<const GncSeRecord*> of_owner (const std::string& owner) const;
    /** The highest number that a record of the kind has, or 0. */
    int64_t last_number (const std::string& kind) const;

    void put (const GncSeRecord& record);
    void remove (const std::string& id);

    /** The records that have been put or removed since this was last asked
     *  for; @a all if anything may have been. One caller per book. */
    struct Changed
    {
        bool all;
        std::vector<std::string> ids;
    };
    Changed take_changed ();

protected:
    /** A change has been made. @a is_new is false if there was one that
     *  it replaces. */
    virtual void save (const GncSeRecord&, bool) {}
    virtual void drop (const GncSeRecord&) {}

    /** For filling the store with what is stored: nothing is told. */
    void fill (const GncSeRecord& record);
    void empty ();

private:
    /* By the kind or the owner, and then by when it was made. */
    using Index = std::set<std::pair<std::string, std::pair<time64, std::string>>>;
    void forget (const GncSeRecord& record);
    std::vector<const GncSeRecord*> at (const Index& index,
                                        const std::string& key) const;

    std::map<std::string, GncSeRecord> m_records;
    Index m_by_kind;
    Index m_by_owner;
    std::set<std::pair<std::string, int64_t>> m_numbers;
    bool m_all_changed {true};
    std::vector<std::string> m_changed;
};

/** @name For backends
 *
 * As for the supporting documents (gnc-se-documents.hpp).
 @{ */
void gnc_se_book_set_record_store (QofBook* book,
                                   std::shared_ptr<GncSeRecordStore> store);
std::shared_ptr<GncSeRecordStore>
gnc_se_book_get_record_store (const QofBook* book);
void gnc_se_records_to_book (QofBook* book);
/** @} */

/** @name The records
 @{ */
/** A book's records; never null, and valid until the book gets another
 *  store. */
const GncSeRecordStore& gnc_se_book_get_records (const QofBook* book);

/** What has changed; see GncSeRecordStore::take_changed(). */
GncSeRecordStore::Changed gnc_se_take_changed_records (QofBook* book);

/** The number that comes next in the series of a kind: 1, unless another
 *  one was chosen to begin with. */
int64_t gnc_se_record_next_number (const QofBook* book, const std::string& kind);

/** Choose the number that a series begins with.
 *  @return false once a number of it has been taken, and for a number that
 *  is not from 1 to 999999999. */
bool gnc_se_record_begin_numbers (QofBook* book, const std::string& kind,
                                  int64_t first);

/** Keep an open record. @a what has its kind, owner and body; with a number,
 *  it is to be the next one of the kind. An @a event is entered in the
 *  processing history, as one of type "register"; none if it is empty.
 *  @return its id, or empty if the kind, the owner or the number is not
 *  one, or if the body is empty. */
std::string gnc_se_record_add (QofBook* book, const GncSeRecord& what,
                               const std::string& event = "");

/** Give an open record another body and owner.
 *  @return false if there is no such record or it is sealed. */
bool gnc_se_record_change (QofBook* book, const std::string& id,
                           const std::string& owner, const std::string& body,
                           const std::string& event = "");

/** Remove an open record that no other one belongs to. A number that it had
 *  is not given again.
 *  @return false if it could not be. */
bool gnc_se_record_remove (QofBook* book, const std::string& id,
                           const std::string& event = "");

/** Seal a record: the open one with the id of @a what, or a new one if that
 *  is empty. It gets the number, owner and body that @a what has. A number
 *  is to be the next one of the kind. With @a trans, a transaction that is
 *  not posted and says of no other record, the two belong together: it is
 *  marked. With @a refers_to, the record only names a transaction that is
 *  there on its own account. @a event is entered in the processing history
 *  as one of type "record", with the checksum after it.
 *  @return its id, or empty if nothing was done. */
std::string gnc_se_record_seal (QofBook* book, const GncSeRecord& what,
                                Transaction* trans, const std::string& event,
                                const Transaction* refers_to = nullptr);

/** Take back a sealed record that has no number, that no other one belongs
 *  to, and whose own transaction is not posted; that transaction is
 *  deleted. The processing history keeps that it was there: an entry of type
 *  "record-removed".
 *  @return false if nothing was done. */
bool gnc_se_record_withdraw (QofBook* book, const std::string& id,
                             const std::string& event);

/** The record that a transaction goes with, or empty. Protected and hashed
 *  like its contents once it is posted, and hashed only where there is one. */
std::string gnc_se_trans_get_record (const Transaction* trans);
/** @} */

/** Part of gnc_se_verify(): the sealed records are held against the
 *  processing history and the transactions, and their numbers against each
 *  other. */
void gnc_se_records_verify (QofBook* book, std::vector<GncSeIssue>& issues);

#endif /* GNC_SE_RECORDS_HPP */
