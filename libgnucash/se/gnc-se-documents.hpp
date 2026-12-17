/********************************************************************\
 * gnc-se-documents.hpp -- GnuCash SE: supporting documents         *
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

/** @file gnc-se-documents.hpp
 *  @brief The supporting documents of a book: which there are, and which
 *  transactions they belong to. The files themselves are kept outside the
 *  book by whoever opens it; here is what is known about them.
 *
 * Design: docs/design/12-supporting-documents.md.
 */

#ifndef GNC_SE_DOCUMENTS_HPP
#define GNC_SE_DOCUMENTS_HPP

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <qof.h>
#include <Transaction.h>

#include "gnc-se.hpp"

/** A document, as it was received. */
struct GncSeDocument
{
    std::string id;       ///< 32 characters of 0-9 and a-f.
    int64_t number = 0;   ///< 1, 2, 3, ... in the order they came in.
    std::string name;     ///< The name of the file.
    std::string kind;     ///< E.g. "application/pdf".
    int64_t size = 0;     ///< In bytes.
    std::string sha256;   ///< Of what is in the file, which it is named by.
    std::string note;
    time64 added = 0;
    std::string added_by;
};

/** That a document belongs to a transaction. A link to a posted
 *  transaction is never removed; it can be struck out. */
struct GncSeDocumentLink
{
    int64_t number = 0;   ///< In the order they were made.
    std::string document; ///< The id of the document.
    std::string trans;    ///< The GUID of the transaction, as text.
    time64 linked = 0;
    std::string linked_by;
    time64 struck = 0;    ///< When it was struck out, or 0.
    std::string struck_by;
    std::string reason;   ///< Why it was struck out.
};

/** Where what is known about the documents is kept. All of it is in
 *  memory; what keeps it stored is told of each change as it happens. */
class GncSeDocumentStore
{
public:
    virtual ~GncSeDocumentStore () = default;

    const std::map<std::string, GncSeDocument>& documents () const
    {
        return m_documents;
    }
    const std::map<int64_t, GncSeDocumentLink>& links () const { return m_links; }
    const GncSeDocument* document (const std::string& id) const;
    /** The links of a document or of a transaction, in the order they
     *  were made. */
    std::vector<const GncSeDocumentLink*>
    links_of_document (const std::string& id) const;
    std::vector<const GncSeDocumentLink*>
    links_of_trans (const std::string& trans) const;

    void put (const GncSeDocument& document);
    void put (const GncSeDocumentLink& link);
    void remove_document (const std::string& id);
    void remove_link (int64_t number);

    int64_t next_document () const;
    int64_t next_link () const;

protected:
    /** A change has been made. @a is_new is false if there was one that
     *  it replaces. */
    virtual void save (const GncSeDocument&, bool) {}
    virtual void save (const GncSeDocumentLink&, bool) {}
    virtual void drop_document (const GncSeDocument&) {}
    virtual void drop_link (const GncSeDocumentLink&) {}

    /** For filling the store with what is stored: nothing is told. */
    void fill (const GncSeDocument& document);
    void fill (const GncSeDocumentLink& link);
    void empty ();

private:
    std::map<std::string, GncSeDocument> m_documents;
    std::map<int64_t, GncSeDocumentLink> m_links;
    std::multimap<std::string, int64_t> m_by_document;
    std::multimap<std::string, int64_t> m_by_trans;
};

/** @name For backends
 *
 * A book whose backend gives it no store has its documents in its slots.
 @{ */
/** Give the book the store of its backend. What the slots hold is moved
 *  into it. Nothing is saved: a backend calls this while it loads or
 *  saves the book. */
void gnc_se_book_set_document_store (QofBook* book,
                                     std::shared_ptr<GncSeDocumentStore> store);
std::shared_ptr<GncSeDocumentStore>
gnc_se_book_get_document_store (const QofBook* book);
/** Put what the store of a backend holds back in the slots of the book,
 *  before the book is saved with another backend. */
void gnc_se_documents_to_book (QofBook* book);
/** @} */

/** @name The documents
 *
 * Each of these that changes something enters it in the processing
 * history, signed by the one who acts (gnc_se_set_actor()).
 @{ */
enum class GncSeDocumentFault
{
    NONE,
    UNKNOWN,        ///< There is no such document, or it is not linked there.
    NAME_MISSING,
    REASON_MISSING,
    LINKED_ALREADY,
    POSTED,         ///< It belongs to a posted transaction and stays there.
    NOT_POSTED,     ///< Only a link to a posted transaction is struck out.
    STRUCK_ALREADY,
};

/** Enter a document that has been received; @a id, @a number, @a added and
 *  @a added_by are filled in. @return the document, or nothing without a
 *  name or a SHA-256. */
std::optional<GncSeDocument> gnc_se_document_add (QofBook* book,
                                                  const GncSeDocument& what);

GncSeDocumentFault gnc_se_document_change (QofBook* book, const std::string& id,
                                           const std::string& name,
                                           const std::string& note);

/** Forget a document, and its links to transactions that are not posted. */
GncSeDocumentFault gnc_se_document_remove (QofBook* book, const std::string& id);

GncSeDocumentFault gnc_se_document_link (const std::string& id,
                                         Transaction* trans);
GncSeDocumentFault gnc_se_document_unlink (const std::string& id,
                                           Transaction* trans);
GncSeDocumentFault gnc_se_document_strike (const std::string& id,
                                           Transaction* trans,
                                           const std::string& reason);

/** The transaction is about to be deleted: its documents belong to it no
 *  more. For one that is not posted. */
void gnc_se_trans_drop_documents (Transaction* trans);

/** The documents of @a from that are not struck out belong to @a to as
 *  well: for the copy of a corrected transaction. */
void gnc_se_trans_share_documents (const Transaction* from, Transaction* to);

/** A book's documents and links; never null, and valid until the book
 *  gets another store. */
const GncSeDocumentStore& gnc_se_book_get_documents (const QofBook* book);
/** @} */

/** Part of gnc_se_verify(): what is known about the documents is held
 *  against the processing history, and links against the transactions. */
void gnc_se_documents_verify (QofBook* book, std::vector<GncSeIssue>& issues);

#endif /* GNC_SE_DOCUMENTS_HPP */
