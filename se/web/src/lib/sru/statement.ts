// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';

/**
 * The rows of the income tax return that are worked out from the books
 * (design 18): the fields of INK2R for a limited company, and the balance
 * sheet and the income statement of NE for a sole trader. The server works
 * them out and makes the files; here is how they are laid out and named.
 */
export type SruStatement = Schemas['SruStatement'];
export type SruRow = Schemas['SruRow'];
export type SruYear = Schemas['SruYear'];
export type SruFiling = Schemas['SruFiling'];
export type SruSuggestion = Schemas['SruSuggestion'];
export type SruPart = SruRow['part'];
export type SruFileName = Schemas['SruFile']['name'];
export type LegalForm = NonNullable<Schemas['SruYears']['legal_form']>;

/** The parts of a form in the order that they are shown. */
const order: readonly SruPart[] = ['assets', 'equity-liabilities', 'result', 'year'];

/** Whether a row has anything in it to show. */
export function isUsed(row: SruRow): boolean {
	return row.amount !== 0 || row.accounts.length > 0;
}

/** The rows of a statement under the parts of the form. A part without
 *  rows is left out; the rows keep the order of the form. Without @a all,
 *  the rows that nothing is in are left out too. */
export function byPart(rows: readonly SruRow[], all: boolean): { part: SruPart; rows: SruRow[] }[] {
	return order
		.map((part) => ({
			part,
			rows: rows.filter((row) => row.part === part && (all || isUsed(row)))
		}))
		.filter((one) => one.rows.length > 0);
}

/** What Skatteverket calls the block of a form for a period of taxation:
 *  "INK2R-2026P4". */
export function blockName(form: string, period: string): string {
	return `${form}-${period}`;
}

/** The files that hold: those that were made last. */
export function lastFiling(statement: Pick<SruStatement, 'filings'>): SruFiling | undefined {
	return statement.filings.at(-1);
}

/** Where one of the two files of a filing is. */
export function fileAddress(company: string, filing: number, name: SruFileName): string {
	return `/api/v1/companies/${encodeURIComponent(company)}/sru/filings/${filing}/files/${name}`;
}

/** The accounts that are suggested a code without anybody having to look
 *  closer: those that have none and whose number settles where they
 *  belong. One that has other codes was given them by somebody. */
export function plainSuggestions(items: readonly SruSuggestion[]): string[] {
	return items.filter((one) => !one.current && !one.review).map((one) => one.account);
}

/** The year to take care of next: the latest one that has ended and whose
 *  files do not say what the books say. */
export function nextYear(years: readonly SruYear[], today: string): SruYear | undefined {
	return years.find(
		(year) => year.end < today && (year.state === 'open' || year.state === 'changed')
	);
}
