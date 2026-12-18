// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { isDate, type IsoDate } from '#lib/dates.js';
import { fromApi, parseAmount, toApi, zero, type Amount } from '#lib/money.js';

/**
 * A voucher while it is being written: the fields hold what was typed,
 * right or wrong, and everything else is worked out from them. The table,
 * the quick line and the templates are three ways to fill one of these in.
 */
export type DraftLine = {
	/** Stays with the line while lines are added and removed around it. */
	key: number;
	/** The id of the account; "" until one is chosen. */
	account: string;
	debit: string;
	credit: string;
	text: string;
	/** The amount in the account's currency, where that is not the company's. */
	foreign: string;
	/** Cost centres, projects and the like that the line had when it was
	 *  read. They are shown, and go back as they came. */
	objects?: Schemas['LineObject'][];
};

export type Draft = {
	/** Set for a voucher that is being changed; not for a new one. */
	id?: string;
	etag?: string;
	date: string;
	series: string;
	text: string;
	/** The VAT period that the voucher belongs to, where that is another
	 *  than the one of its date; absent or "" where it is not. */
	vatPeriod?: string;
	lines: DraftLine[];
};

/** What has to be known about an account to write a voucher on it. */
export type DraftAccount = Pick<
	Schemas['Account'],
	'id' | 'number' | 'name' | 'currency' | 'placeholder' | 'hidden' | 'vat_box'
>;

export type DraftContext = {
	accounts: ReadonlyMap<string, DraftAccount>;
	/** The company's currency. */
	currency: string;
	/** Posted through this date; "" if nothing is. */
	lockDate: string;
};

let nextKey = 1;

export function emptyLine(): DraftLine {
	return { key: nextKey++, account: '', debit: '', credit: '', text: '', foreign: '' };
}

/** A new voucher: a date, a series and two lines to start on. */
export function emptyDraft(date: IsoDate, series: string): Draft {
	return { date, series, text: '', lines: [emptyLine(), emptyLine()] };
}

export function isEmptyLine(line: DraftLine): boolean {
	return (
		line.account === '' &&
		line.debit.trim() === '' &&
		line.credit.trim() === '' &&
		line.text.trim() === '' &&
		line.foreign.trim() === ''
	);
}

/** The line's amount, debit positive and credit negative; null where the
 *  line does not (yet) say one amount on one side. */
export function lineAmount(line: DraftLine): Amount | null {
	const debit = line.debit.trim();
	const credit = line.credit.trim();
	if ((debit === '') === (credit === '')) return null;
	const amount = parseAmount(debit || credit);
	if (amount === null || amount === zero) return null;
	return debit ? amount : -amount;
}

export type Totals = { debit: Amount; credit: Amount; difference: Amount };

/** The sums of the lines that say an amount. The difference is debit less
 *  credit: zero when the voucher balances. */
export function totals(draft: Draft): Totals {
	let debit = zero;
	let credit = zero;
	for (const line of draft.lines) {
		const amount = lineAmount(line);
		if (amount === null) continue;
		if (amount > zero) debit += amount;
		else credit -= amount;
	}
	return { debit, credit, difference: debit - credit };
}

/**
 * Put on the line what makes the voucher balance: the difference of the
 * other lines, on the side it belongs. False if there is nothing to put.
 */
export function fillRest(draft: Draft, index: number): boolean {
	let others = zero;
	draft.lines.forEach((line, at) => {
		if (at !== index) others += lineAmount(line) ?? zero;
	});
	if (others === zero) return false;
	const line = draft.lines[index];
	line.debit = others < zero ? typed(-others) : '';
	line.credit = others > zero ? typed(others) : '';
	return true;
}

/** An amount as a person would type it in a field: no grouping, a comma. */
export function typed(amount: Amount): string {
	return toApi(amount).replace('.', ',');
}

/** Lines to write on: always an empty one at the end to go on in. */
export function keepLineToWriteOn(draft: Draft) {
	const last = draft.lines.at(-1);
	if (!last || !isEmptyLine(last)) draft.lines.push(emptyLine());
}

/* --- What is wrong with it ---------------------------------------------- */

/** One thing that is wrong. @a field is "date", "lines" or
 *  "lines[KEY].account" (and .debit, .credit, .foreign), by the line's key. */
export type Problem = {
	field: string;
	code:
		| 'date.invalid'
		| 'voucher.date-locked'
		| 'voucher.too-few-lines'
		| 'voucher.unbalanced'
		| 'line.account-missing'
		| 'line.account-unknown'
		| 'line.amount-missing'
		| 'line.amount-invalid'
		| 'line.both-sides'
		| 'line.foreign-missing'
		| 'line.foreign-invalid';
};

/**
 * Everything that is wrong with the voucher, at once: the server would
 * say one thing at a time. Empty lines are not part of the voucher.
 */
export function validate(draft: Draft, context: DraftContext): Problem[] {
	const problems: Problem[] = [];
	if (!isDate(draft.date)) problems.push({ field: 'date', code: 'date.invalid' });
	else if (context.lockDate && draft.date <= context.lockDate)
		problems.push({ field: 'date', code: 'voucher.date-locked' });

	const lines = draft.lines.filter((line) => !isEmptyLine(line));
	let complete = true;
	for (const line of lines) {
		const at = `lines[${line.key}]`;
		const account = context.accounts.get(line.account);
		if (line.account === '')
			problems.push({ field: `${at}.account`, code: 'line.account-missing' });
		else if (!account || account.placeholder)
			problems.push({ field: `${at}.account`, code: 'line.account-unknown' });

		const debit = line.debit.trim();
		const credit = line.credit.trim();
		if (debit && credit) problems.push({ field: `${at}.credit`, code: 'line.both-sides' });
		else if (!debit && !credit)
			problems.push({ field: `${at}.debit`, code: 'line.amount-missing' });
		else {
			const amount = parseAmount(debit || credit);
			if (amount === null || amount <= zero)
				problems.push({
					field: `${at}.${debit ? 'debit' : 'credit'}`,
					code: 'line.amount-invalid'
				});
		}

		if (account && account.currency !== context.currency) {
			const foreign = line.foreign.trim();
			if (foreign === '') problems.push({ field: `${at}.foreign`, code: 'line.foreign-missing' });
			else {
				const amount = parseAmount(foreign);
				if (amount === null || amount <= zero)
					problems.push({ field: `${at}.foreign`, code: 'line.foreign-invalid' });
			}
		}
		if (lineAmount(line) === null) complete = false;
	}
	if (lines.length < 2) problems.push({ field: 'lines', code: 'voucher.too-few-lines' });
	else if (complete && totals(draft).difference !== zero)
		problems.push({ field: 'lines', code: 'voucher.unbalanced' });
	return problems;
}

/* --- To and from the API ------------------------------------------------ */

/**
 * The voucher as the API takes it, and for each of its lines the key of
 * the draft's line, so that what the server says about "lines[2]" can be
 * shown on the right line. Only for a draft that validate() has passed.
 */
export function toNewVoucher(
	draft: Draft,
	context: DraftContext
): { voucher: Schemas['NewVoucher']; keys: number[] } {
	const keys: number[] = [];
	const lines: Schemas['NewVoucherLine'][] = [];
	for (const line of draft.lines) {
		const amount = lineAmount(line);
		if (isEmptyLine(line) || amount === null) continue;
		const sent: Schemas['NewVoucherLine'] = { account: line.account, amount: toApi(amount) };
		if (line.text.trim()) sent.text = line.text.trim();
		const account = context.accounts.get(line.account);
		if (account && account.currency !== context.currency) {
			// The same sign as the amount in the books.
			const foreign = parseAmount(line.foreign) ?? zero;
			sent.foreign_amount = toApi(amount < zero ? -foreign : foreign);
		}
		if (line.objects?.length)
			// The name of the dimension is the company's, and is only read.
			sent.objects = line.objects.map(({ dimension, code, name }) => ({
				dimension,
				code,
				...(name && { name })
			}));
		lines.push(sent);
		keys.push(line.key);
	}
	const voucher: Schemas['NewVoucher'] = { date: draft.date, lines };
	if (draft.text.trim()) voucher.text = draft.text.trim();
	if (draft.series) voucher.series = draft.series;
	if (draft.vatPeriod) voucher.vat_period = draft.vatPeriod;
	return { voucher, keys };
}

/** A voucher from the server, to change. */
export function fromVoucher(voucher: Schemas['Voucher']): Draft {
	return {
		id: voucher.id,
		etag: voucher.etag,
		date: voucher.date,
		series: voucher.series,
		text: voucher.text,
		vatPeriod: voucher.vat_period ?? '',
		lines: voucher.lines.map((line) => {
			const amount = fromApi(line.amount);
			const foreign = line.foreign_amount ? fromApi(line.foreign_amount) : null;
			return {
				key: nextKey++,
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

/** What a line is about, to show: "Projekt 47 Ombyggnad". */
export function objectText(object: Schemas['LineObject']): string {
	return [object.dimension_name ?? object.dimension, object.code, object.name]
		.filter(Boolean)
		.join(' ');
}

/**
 * Where the server's "lines[2].amount" is in the draft: the same form of
 * field that validate() gives. @a keys is from toNewVoucher().
 */
export function fieldOfServer(field: string, draft: Draft, keys: readonly number[]): string {
	const match = /^lines\[(\d+)\](?:\.(\w+))?$/.exec(field);
	if (!match) return ['text', 'series', 'date', 'vat_period'].includes(field) ? field : 'lines';
	const key = keys[Number(match[1])];
	const line = draft.lines.find((candidate) => candidate.key === key);
	if (!line) return 'lines';
	const part =
		match[2] === 'foreign_amount'
			? 'foreign'
			: match[2] === 'amount'
				? line.credit.trim()
					? 'credit'
					: 'debit'
				: (match[2] ?? 'account');
	return `lines[${key}].${part}`;
}
