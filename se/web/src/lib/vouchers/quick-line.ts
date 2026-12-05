// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { parseDateInput, type IsoDate } from '#lib/dates.js';
import { parseAmount, zero, type Amount } from '#lib/money.js';
import { emptyLine, typed, type Draft, type DraftContext } from './draft';

/**
 * A whole voucher on one line of text, as gcse takes it on its command
 * line, with a few additions for someone who types many of them:
 *
 *   [date] [text ...] ACCOUNT:AMOUNT[@FOREIGN] ...
 *
 *   15 Hyra januari 5010:12000 1930:=
 *   Växling 1940:1150@100 1930:-1150
 *
 * - A part that is an account number, a colon and an amount is a line of
 *   the voucher; everything else is the date and the text.
 * - The first part is the date if it reads as one (the short forms of
 *   the date field); otherwise the voucher keeps the date it had.
 * - A positive amount is debit and a negative one credit; "k" (or "c")
 *   after it says credit and "d" debit; "=" is what is left to balance.
 * - After "@" comes the amount in the account's currency.
 */
export type QuickProblem = {
	/** The part of the line that is wrong; "" for the line as a whole. */
	part: string;
	code:
		| 'quick.no-lines'
		| 'quick.account-unknown'
		| 'quick.account-heading'
		| 'quick.amount-invalid'
		| 'quick.foreign-invalid'
		| 'quick.two-rests'
		| 'quick.nothing-to-balance';
};

export type QuickLine = {
	/** The date, if the line gave one. */
	date: IsoDate | null;
	text: string;
	lines: { account: string; amount: Amount; foreign: Amount | null }[];
	problems: QuickProblem[];
};

const linePart = /^(\d[\w.-]*):(.*)$/;

/** Whether the text is a quick line at all: it has a part that is a line. */
export function looksLikeQuickLine(input: string): boolean {
	return input
		.trim()
		.split(/\s+/)
		.some((part) => linePart.test(part));
}

function amountOf(text: string): Amount | 'rest' | null {
	if (text === '=') return 'rest';
	const match = /^(.*?)([dkc])?$/i.exec(text);
	if (!match) return null;
	const amount = parseAmount(match[1]);
	if (amount === null || amount === zero) return null;
	const side = match[2]?.toLowerCase();
	// A side that is said wins over the sign.
	if (side === 'd') return amount < zero ? -amount : amount;
	if (side === 'k' || side === 'c') return amount > zero ? -amount : amount;
	return amount;
}

/**
 * Read the line against the chart of accounts. What cannot be read is
 * said part by part; the lines that could be read are there all the same,
 * so that the user sees how far it got.
 */
export function parseQuickLine(input: string, base: IsoDate, context: DraftContext): QuickLine {
	const byNumber = new Map(
		[...context.accounts.values()].map((account) => [account.number, account])
	);
	const result: QuickLine = { date: null, text: '', lines: [], problems: [] };
	const words: string[] = [];
	const rests: number[] = [];

	const parts = input.trim().split(/\s+/).filter(Boolean);
	parts.forEach((part, index) => {
		const match = linePart.exec(part);
		if (!match) {
			if (index === 0) {
				const date = parseDateInput(part, base);
				if (date) {
					result.date = date;
					return;
				}
			}
			words.push(part);
			return;
		}
		const account = byNumber.get(match[1]);
		if (!account) return void result.problems.push({ part, code: 'quick.account-unknown' });
		if (account.placeholder)
			return void result.problems.push({ part, code: 'quick.account-heading' });

		const [amountText, foreignText] = match[2].split('@', 2);
		const amount = amountOf(amountText);
		if (amount === null) return void result.problems.push({ part, code: 'quick.amount-invalid' });
		let foreign: Amount | null = null;
		if (foreignText !== undefined) {
			foreign = parseAmount(foreignText);
			if (foreign === null || foreign === zero)
				return void result.problems.push({ part, code: 'quick.foreign-invalid' });
			if (foreign < zero) foreign = -foreign;
		}
		if (amount === 'rest') rests.push(result.lines.length);
		result.lines.push({ account: account.id, amount: amount === 'rest' ? zero : amount, foreign });
	});
	result.text = words.join(' ');

	if (result.lines.length === 0 && result.problems.length === 0)
		result.problems.push({ part: '', code: 'quick.no-lines' });
	if (rests.length > 1) result.problems.push({ part: '=', code: 'quick.two-rests' });
	else if (rests.length === 1) {
		// What the other lines leave, on the side where it balances.
		let others = zero;
		result.lines.forEach((line, index) => {
			if (index !== rests[0]) others += line.amount;
		});
		if (others !== zero) result.lines[rests[0]].amount = -others;
		// Not said on top of a line that could not be read: that is the fault.
		else if (result.problems.length === 0)
			result.problems.push({ part: '=', code: 'quick.nothing-to-balance' });
	}
	return result;
}

/**
 * The voucher that the line describes, in place of what the draft held:
 * its lines, its text, and its date if the line gave one. The series, and
 * a voucher that is being changed, stay what they were.
 */
export function applyQuickLine(draft: Draft, quick: QuickLine) {
	if (quick.date) draft.date = quick.date;
	draft.text = quick.text;
	draft.lines = quick.lines.map((line) => ({
		...emptyLine(),
		account: line.account,
		debit: line.amount > zero ? typed(line.amount) : '',
		credit: line.amount < zero ? typed(-line.amount) : '',
		foreign: line.foreign === null ? '' : typed(line.foreign)
	}));
	while (draft.lines.length < 2) draft.lines.push(emptyLine());
}
