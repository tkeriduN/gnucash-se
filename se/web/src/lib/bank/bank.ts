// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * The accounts at banks, their statements and what the lines of them are
 * in the books (docs/design/17-bank-import.md). What is here knows nothing
 * of the page: it asks the server, and works out what the page shows.
 */

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import { fromApi, toApi, zero } from '#lib/money.js';
import { emptyLine, typed, type Draft } from '#lib/vouchers/draft.js';

export type BankAccount = Schemas['BankAccount'];
export type BankLine = Schemas['BankLine'];
export type BankSuggestion = Schemas['BankSuggestion'];
export type BankMatch = Schemas['BankMatch'];
export type NewBankMatch = Schemas['NewBankMatch'];
export type BankCheck = Schemas['BankCheck'];
export type BankStatement = Schemas['BankStatement'];
export type BankLayout = Schemas['BankLayout'];
export type BankFinding = Schemas['BankFinding'];
export type Reconciliation = Schemas['BankReconciliation'];
export type LineState = BankLine['state'];

/* --- Reading a statement in -------------------------------------------- */

/* The body is the file as it is, and not JSON. */
const asItIs = {
	headers: { 'Content-Type': 'application/octet-stream' },
	bodySerializer: (body: unknown) => body as Blob
};

const layoutQuery = (layout: BankLayout | undefined) =>
	layout && Object.keys(layout).length > 0 ? { layout: JSON.stringify(layout) } : {};

/** What reading the file in would do. Nothing is changed by asking. */
export function checkStatement(
	company: string,
	account: string,
	file: Blob,
	layout?: BankLayout
): Promise<BankCheck> {
	return unwrap(
		api.POST('/companies/{company}/bank-accounts/{bank_account}/statement-check', {
			params: { path: { company, bank_account: account }, query: layoutQuery(layout) },
			body: file as unknown as string,
			...asItIs
		})
	);
}

/** Read the file in, as it was checked: with the same columns, and the etag
 *  of that answer. The same key when it is asked again after no answer. */
export function importStatement(
	company: string,
	account: string,
	file: Blob,
	about: { name: string; etag: string; confirmed: boolean; key: string; layout?: BankLayout }
): Promise<BankStatement> {
	return unwrap(
		api.POST('/companies/{company}/bank-accounts/{bank_account}/statements', {
			params: {
				path: { company, bank_account: account },
				query: {
					name: about.name,
					plan_etag: about.etag,
					...(about.confirmed && { confirmed: true }),
					...layoutQuery(about.layout)
				},
				header: { 'Idempotency-Key': about.key }
			},
			body: file as unknown as string,
			...asItIs
		})
	);
}

/** Rows that were copied out of the internet bank, as a file. */
export function pastedFile(text: string, name: string): File {
	return new File([text.endsWith('\n') ? text : text + '\n'], name, { type: 'text/plain' });
}

/** What a column of a table can be. Several can be text. */
export const columnRoles = [
	'date',
	'text',
	'amount',
	'paid_in',
	'paid_out',
	'balance',
	'counterparty',
	'reference',
	'value_date',
	'bank_id'
] as const;
export type ColumnRole = (typeof columnRoles)[number] | '';

/** What each column of the table is, as the server read it: one for each of
 *  @a width columns. */
export function rolesOf(layout: BankLayout | undefined, width: number): ColumnRole[] {
	const roles: ColumnRole[] = Array.from({ length: width }, () => '');
	if (!layout) return roles;
	const put = (column: number | undefined, role: ColumnRole) => {
		if (column !== undefined && column >= 1 && column <= width && roles[column - 1] === '')
			roles[column - 1] = role;
	};
	for (const role of columnRoles)
		if (role === 'text') (layout.text ?? []).forEach((column) => put(column, 'text'));
		else put(layout[role], role);
	return roles;
}

/** The columns as somebody pointed them out. Where the rows begin and how
 *  days and amounts are written stay as the server read them. */
export function layoutOf(roles: readonly ColumnRole[], read: BankLayout | undefined): BankLayout {
	const layout: BankLayout = {};
	if (read?.header_row !== undefined) layout.header_row = read.header_row;
	if (read?.first_row !== undefined) layout.first_row = read.first_row;
	if (read?.decimal) layout.decimal = read.decimal;
	if (read?.date_order) layout.date_order = read.date_order;
	if (read?.negate) layout.negate = true;
	roles.forEach((role, at) => {
		if (role === '') return;
		if (role === 'text') layout.text = [...(layout.text ?? []), at + 1];
		else layout[role] ??= at + 1;
	});
	return layout;
}

/** What is missing before the columns can be sent: a day, and an amount or
 *  what was paid in or out. */
export function missingRoles(roles: readonly ColumnRole[]): ('date' | 'amount')[] {
	const has = (role: ColumnRole) => roles.includes(role);
	return [
		...(has('date') ? [] : (['date'] as const)),
		...(has('amount') || has('paid_in') || has('paid_out') ? [] : (['amount'] as const))
	];
}

/* --- Lines and what is done with them ----------------------------------- */

export type LineQuery = {
	bank_account?: string;
	state?: LineState;
	text?: string;
	from?: string;
	to?: string;
	after?: string;
	limit?: number;
	suggestions?: boolean;
	newestFirst?: boolean;
};

export function listLines(company: string, query: LineQuery) {
	const { newestFirst, ...rest } = query;
	return unwrap(
		api.GET('/companies/{company}/bank-lines', {
			params: {
				path: { company },
				query: {
					...Object.fromEntries(
						Object.entries(rest).filter(([, value]) => value !== undefined && value !== '')
					),
					...(newestFirst && { order: 'desc' as const })
				}
			}
		})
	);
}

/** One line, with what could be done with it. */
export function readLine(company: string, line: string): Promise<BankLine> {
	return unwrap(
		api.GET('/companies/{company}/bank-lines/{bank_line}', {
			params: { path: { company, bank_line: line } }
		})
	);
}

/** Say what lines are in the books. */
export function createMatch(company: string, match: NewBankMatch, key: string): Promise<BankMatch> {
	return unwrap(
		api.POST('/companies/{company}/bank-matches', {
			params: { path: { company }, header: { 'Idempotency-Key': key } },
			body: match
		})
	);
}

/** Take back what was said of lines. A voucher or a payment stays. */
export async function deleteMatch(company: string, id: string): Promise<void> {
	const path = { company, bank_match: id };
	const now = await unwrap(
		api.GET('/companies/{company}/bank-matches/{bank_match}', { params: { path } })
	);
	await unwrap(
		api.DELETE('/companies/{company}/bank-matches/{bank_match}', {
			params: { path, header: { 'If-Match': `"${now.etag}"` } }
		})
	);
}

/** What is left of a line to do, as an amount; nothing when it is done. */
export const leftOf = (line: Pick<BankLine, 'left'>) => (line.left ? fromApi(line.left) : zero);

/** The text of a voucher that is entered for a line: who it was, when the
 *  text does not say, and the text. As the server makes it for what it
 *  suggests. */
export function voucherText(line: Pick<BankLine, 'text' | 'counterparty'>): string {
	const squeeze = (text: string | undefined) => (text ?? '').trim().replace(/\s+/g, ' ');
	const what = squeeze(line.text);
	const who = squeeze(line.counterparty);
	if (what === '') return who;
	if (who === '' || what.toLowerCase().includes(who.toLowerCase())) return what;
	return `${who}, ${what}`;
}

/** A voucher to write for what is left of a line: its day, its text, and
 *  the money on the account of the books that the bank account is. The
 *  other side is for somebody to fill in. */
export function draftOfLine(
	line: Pick<BankLine, 'date' | 'text' | 'counterparty' | 'left'>,
	bookAccount: string,
	series: string
): Draft {
	const left = leftOf(line);
	return {
		date: line.date,
		series,
		text: voucherText(line),
		lines: [
			{
				...emptyLine(),
				account: bookAccount,
				debit: left > zero ? typed(left) : '',
				credit: left < zero ? typed(-left) : ''
			},
			emptyLine()
		]
	};
}

/** A voucher that was suggested for a line, to change before it is sent. */
export function draftOfEntry(
	entry: NonNullable<NewBankMatch['entry']>,
	date: string,
	series: string
): Draft {
	return {
		date: entry.date ?? date,
		series: entry.series ?? series,
		text: entry.text ?? '',
		vatPeriod: entry.vat_period ?? '',
		lines: entry.lines.map((line) => {
			const amount = fromApi(line.amount);
			const foreign = line.foreign_amount ? fromApi(line.foreign_amount) : null;
			return {
				...emptyLine(),
				account: line.account,
				debit: amount > zero ? typed(amount) : '',
				credit: amount < zero ? typed(-amount) : '',
				text: line.text ?? '',
				foreign: foreign === null ? '' : typed(foreign < zero ? -foreign : foreign),
				...(line.objects?.length && { objects: line.objects })
			};
		})
	};
}

/** What is sent for a voucher that was written for a line: the voucher is
 *  entered and held against the line in one step. */
export function enteredMatch(line: BankLine, entry: Schemas['NewVoucher']): NewBankMatch {
	return {
		how: 'entered',
		lines: [{ line: line.id, amount: toApi(leftOf(line)) }],
		entry
	};
}

/** The first suggestion of each line when it can hardly be anything else:
 *  what "accept all" sends. A transfer is suggested for both of its lines
 *  and sent once; a voucher is the line of one suggestion only. */
export function certainMatches(
	lines: readonly BankLine[]
): { line: BankLine; match: NewBankMatch }[] {
	const taken = new Set<string>();
	const vouchers = new Set<string>();
	const result: { line: BankLine; match: NewBankMatch }[] = [];
	for (const line of lines) {
		const first = line.suggestions[0];
		if (line.state !== 'todo' || !first?.certain) continue;
		const ids = first.match.lines.map((one) => one.line);
		if (ids.some((id) => taken.has(id))) continue;
		if (first.match.voucher && vouchers.has(first.match.voucher)) continue;
		ids.forEach((id) => taken.add(id));
		if (first.match.voucher) vouchers.add(first.match.voucher);
		result.push({ line, match: first.match });
	}
	return result;
}

/* --- Bank accounts and the reconciliation ------------------------------- */

export async function loadBankAccounts(company: string): Promise<BankAccount[]> {
	const all = await unwrap(
		api.GET('/companies/{company}/bank-accounts', { params: { path: { company } } })
	);
	return all.items;
}

/** The statements that were read in for an account, the last one first. */
export async function loadStatements(company: string, account: string): Promise<BankStatement[]> {
	const page = await unwrap(
		api.GET('/companies/{company}/bank-statements', {
			params: { path: { company }, query: { bank_account: account, limit: 100 } }
		})
	);
	return page.items;
}

export function loadReconciliation(
	company: string,
	account: string,
	date: string
): Promise<Reconciliation> {
	return unwrap(
		api.GET('/companies/{company}/bank-accounts/{bank_account}/reconciliation', {
			params: { path: { company, bank_account: account }, query: date ? { date } : {} }
		})
	);
}

/** The account that the page shows: the one that was asked for, or else the
 *  first that is not hidden. */
export function chosenAccount(
	accounts: readonly BankAccount[],
	wanted: string | null
): BankAccount | undefined {
	return (
		accounts.find((one) => one.id === wanted) ?? accounts.find((one) => !one.hidden) ?? accounts[0]
	);
}
