// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { parseDateInput, type IsoDate } from '#lib/dates.js';
import { parseAmount, zero, type Amount } from '#lib/money.js';
import { emptyLine, typed, type Draft, type DraftContext } from './draft';
import { currencyDecimals, findTemplate, spread, type Template } from './templates';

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
 *
 * Or a voucher template with an amount:
 *
 *   [date] [text ...] /NAME [AMOUNT]
 *
 *   15 /hyra 12000
 *
 * - The name is the template's, whatever the case of the letters, or as
 *   much of its beginning as tells it from the others.
 * - Without an amount the lines come without amounts, to be filled in.
 * - A text before the slash is the voucher's instead of the template's.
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
		| 'quick.nothing-to-balance'
		| 'quick.template-unknown'
		| 'quick.template-ambiguous';
};

export type QuickLine = {
	/** The date, if the line gave one. */
	date: IsoDate | null;
	text: string;
	/** The series, if a template gave one. */
	series: string | null;
	/** An amount of zero is a line that is there to be filled in. */
	lines: { account: string; amount: Amount; foreign: Amount | null; text: string }[];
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
export function parseQuickLine(
	input: string,
	base: IsoDate,
	context: DraftContext,
	templates: readonly Template[] = []
): QuickLine {
	const byNumber = new Map(
		[...context.accounts.values()].map((account) => [account.number, account])
	);
	const result: QuickLine = { date: null, text: '', series: null, lines: [], problems: [] };
	const words: string[] = [];
	const rests: number[] = [];

	const parts = input.trim().split(/\s+/).filter(Boolean);
	const slash = parts.findIndex((part) => part.startsWith('/'));
	if (slash >= 0) return withTemplate(parts, slash, result, base, context, templates);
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
		result.lines.push({
			account: account.id,
			amount: amount === 'rest' ? zero : amount,
			foreign,
			text: ''
		});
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

/** "[date] [text ...] /NAME [AMOUNT]": the parts from @a slash on name a
 *  template and say the amount to use it with. */
function withTemplate(
	parts: string[],
	slash: number,
	result: QuickLine,
	base: IsoDate,
	context: DraftContext,
	templates: readonly Template[]
): QuickLine {
	const before = parts.slice(0, slash);
	if (before.length > 0) {
		const date = parseDateInput(before[0], base);
		if (date) {
			result.date = date;
			before.shift();
		}
	}
	const named = [parts[slash].slice(1), ...parts.slice(slash + 1)].filter(Boolean);
	// The whole of it may be a name that ends in a number; otherwise the
	// last part is the amount, if it reads as one.
	let found = findTemplate(templates, named.join(' '));
	let amount: Amount = zero;
	if (typeof found === 'string' && named.length > 1) {
		const last = named[named.length - 1];
		const parsed = parseAmount(last);
		const shorter = findTemplate(templates, named.slice(0, -1).join(' '));
		if (typeof shorter !== 'string' || found === 'unknown') {
			found = shorter;
			if (typeof shorter !== 'string') {
				if (parsed === null || parsed <= zero) {
					result.problems.push({ part: last, code: 'quick.amount-invalid' });
					return result;
				}
				amount = parsed;
			}
		}
	}
	if (typeof found === 'string') {
		result.problems.push({
			part: '/' + named.join(' '),
			code: found === 'unknown' ? 'quick.template-unknown' : 'quick.template-ambiguous'
		});
		return result;
	}
	result.text = before.join(' ') || found.text;
	result.series = found.series ?? null;
	result.lines = spread(found, amount, currencyDecimals(context.currency)).map((line) => ({
		...line,
		foreign: null
	}));
	return result;
}

/**
 * The voucher that the line describes, in place of what the draft held:
 * its lines, its text, its date if the line gave one, and its series if
 * a template gave one. A voucher that is being changed stays the same
 * voucher.
 */
export function applyQuickLine(draft: Draft, quick: QuickLine) {
	if (quick.date) draft.date = quick.date;
	if (quick.series) draft.series = quick.series;
	draft.text = quick.text;
	draft.lines = quick.lines.map((line) => ({
		...emptyLine(),
		account: line.account,
		debit: line.amount > zero ? typed(line.amount) : '',
		credit: line.amount < zero ? typed(-line.amount) : '',
		text: line.text,
		foreign: line.foreign === null ? '' : typed(line.foreign)
	}));
	while (draft.lines.length < 2) draft.lines.push(emptyLine());
}
