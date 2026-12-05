// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import { fromApi, parseAmount, toApi, zero, type Amount } from '#lib/money.js';
import { emptyLine, isEmptyLine, lineAmount, typed, type Draft } from './draft';

/**
 * Voucher templates ("konteringsmallar"): a voucher to start from. The
 * server keeps them; what a template comes to with an amount is worked
 * out here, in whole numbers, and put in the draft like anything else
 * that is typed.
 */
export type Template = Schemas['VoucherTemplate'];
export type Share = Schemas['TemplateLine']['share'];
export type Side = 'debit' | 'credit';

export async function loadTemplates(company: string): Promise<Template[]> {
	const list = await unwrap(
		api.GET('/companies/{company}/voucher-templates', { params: { path: { company } } })
	);
	return list.items;
}

/* --- Using one ---------------------------------------------------------- */

/** The smallest amount of a currency with so many decimals, in millionths. */
const step = (decimals: number) => 10n ** BigInt(6 - Math.min(Math.max(decimals, 0), 6));

/**
 * So many percent of the amount, to the currency's decimals; a half is
 * rounded away from zero, as the server rounds. @a percent is the API's
 * text, with up to six decimals.
 */
export function percentOf(amount: Amount, percent: string, decimals = 2): Amount {
	const unit = step(decimals);
	// Millionths of an amount times millionths of a percent.
	const product = amount * fromApi(percent);
	const whole = 100n * 1_000_000n * unit;
	const negative = product < zero;
	const absolute = negative ? -product : product;
	const rounded = ((absolute * 2n + whole) / (whole * 2n)) * unit;
	return negative ? -rounded : rounded;
}

export type Spread = { account: string; amount: Amount; text: string };

/**
 * The lines of the template when it is used with an amount: debit
 * positive and credit negative. Each percentage is rounded for itself,
 * and the rest line takes what is left, so the lines always balance. A
 * line that comes to nothing has the amount zero: its account is there
 * to be filled in.
 */
export function spread(template: Pick<Template, 'lines'>, amount: Amount, decimals = 2): Spread[] {
	let others = zero;
	let rest = -1;
	const lines = template.lines.map((line, index): Spread => {
		let value = zero;
		if (line.share === 'rest') rest = index;
		else {
			value =
				line.share === 'percent'
					? percentOf(amount, line.value ?? '0', decimals)
					: fromApi(line.value ?? '0');
			if (line.side === 'credit') value = -value;
			others += value;
		}
		return { account: line.account, amount: value, text: line.text ?? '' };
	});
	if (rest >= 0) lines[rest].amount = -others;
	return lines;
}

/**
 * The voucher that the template gives, in place of the draft's lines.
 * The template's text and series are taken where it has them; the date,
 * and a voucher that is being changed, stay what they were.
 */
export function applyTemplate(draft: Draft, template: Template, amount: Amount, decimals = 2) {
	if (template.text) draft.text = template.text;
	if (template.series) draft.series = template.series;
	draft.lines = spread(template, amount, decimals).map((line) => ({
		...emptyLine(),
		account: line.account,
		debit: line.amount > zero ? typed(line.amount) : '',
		credit: line.amount < zero ? typed(-line.amount) : '',
		text: line.text
	}));
	while (draft.lines.length < 2) draft.lines.push(emptyLine());
}

const folded = (name: string) => name.trim().toLocaleLowerCase('sv');

/**
 * The template that a typed name means: the one with that name, whatever
 * the case of the letters, or else the only one whose name begins so.
 */
export function findTemplate(
	templates: readonly Template[],
	name: string
): Template | 'unknown' | 'ambiguous' {
	const wanted = folded(name);
	if (wanted === '') return 'unknown';
	const exact = templates.find((template) => folded(template.name) === wanted);
	if (exact) return exact;
	const begins = templates.filter((template) => folded(template.name).startsWith(wanted));
	return begins.length === 1 ? begins[0] : begins.length === 0 ? 'unknown' : 'ambiguous';
}

/** The number of decimals that amounts in a currency have; two where the
 *  browser does not know the currency. */
export function currencyDecimals(currency: string): number {
	try {
		return (
			new Intl.NumberFormat('en', { style: 'currency', currency }).resolvedOptions()
				.maximumFractionDigits ?? 2
		);
	} catch {
		return 2;
	}
}

/* --- Writing one -------------------------------------------------------- */

/** A template while it is being written: the fields hold what was typed. */
export type FormLine = {
	key: number;
	account: string;
	share: Share;
	side: Side;
	value: string;
	text: string;
};

export type TemplateForm = {
	name: string;
	text: string;
	series: string;
	lines: FormLine[];
};

let nextKey = 1;

export function emptyFormLine(share: Share = 'percent', side: Side = 'debit'): FormLine {
	return { key: nextKey++, account: '', share, side, value: '', text: '' };
}

/** A new template to fill in: a line that shares and one that takes the rest. */
export function emptyForm(): TemplateForm {
	return { name: '', text: '', series: '', lines: [emptyFormLine(), emptyFormLine('rest')] };
}

/** A number of the API as a person would type it: a comma, nothing more. */
const typedNumber = (value: string | undefined) => (value ?? '').replace('.', ',');

export function formOf(template: Template): TemplateForm {
	return {
		name: template.name,
		text: template.text,
		series: template.series ?? '',
		lines: template.lines.map((line) => ({
			key: nextKey++,
			account: line.account,
			share: line.share,
			side: line.side ?? 'debit',
			value: typedNumber(line.value),
			text: line.text ?? ''
		}))
	};
}

/**
 * A template of the voucher that is being written: its accounts with the
 * amounts as they stand, and the last line as the one that takes the
 * rest. The user then says which lines are percentages.
 */
export function formOfDraft(draft: Draft): TemplateForm {
	const lines = draft.lines
		.filter((line) => !isEmptyLine(line) && line.account !== '')
		.map((line): FormLine => {
			const amount = lineAmount(line);
			return {
				key: nextKey++,
				account: line.account,
				share: 'amount',
				side: amount !== null && amount < zero ? 'credit' : 'debit',
				value: amount === null ? '' : typed(amount < zero ? -amount : amount),
				text: line.text.trim()
			};
		});
	if (lines.length > 0) {
		const last = lines[lines.length - 1];
		last.share = 'rest';
		last.value = '';
	}
	while (lines.length < 2) lines.push(emptyFormLine(lines.length === 0 ? 'percent' : 'rest'));
	return { name: '', text: draft.text.trim(), series: draft.series, lines };
}

export const mostLines = 40;
export const longestName = 60;

/** One thing that is wrong with a template. @a field is "name", "lines" or
 *  "lines[KEY].account" (and .value), by the line's key. */
export type TemplateProblem = {
	field: string;
	code:
		| 'name-missing'
		| 'name-too-long'
		| 'too-few-lines'
		| 'too-many-lines'
		| 'rest-line'
		| 'account-missing'
		| 'value-invalid';
};

const isUnused = (line: FormLine) =>
	line.account === '' && line.value.trim() === '' && line.text.trim() === '';

/** Everything that is wrong with the template, at once. Lines that
 *  nothing has been written on are not part of it. */
export function validateTemplate(form: TemplateForm): TemplateProblem[] {
	const problems: TemplateProblem[] = [];
	const name = form.name.trim();
	if (name === '') problems.push({ field: 'name', code: 'name-missing' });
	else if ([...name].length > longestName) problems.push({ field: 'name', code: 'name-too-long' });

	const lines = form.lines.filter((line) => !isUnused(line));
	for (const line of lines) {
		const at = `lines[${line.key}]`;
		if (line.account === '') problems.push({ field: `${at}.account`, code: 'account-missing' });
		if (line.share !== 'rest') {
			const value = parseAmount(line.value);
			if (value === null || value <= zero || (line.share === 'percent' && value > fromApi('1000')))
				problems.push({ field: `${at}.value`, code: 'value-invalid' });
		}
	}
	if (lines.length < 2) problems.push({ field: 'lines', code: 'too-few-lines' });
	else if (lines.length > mostLines) problems.push({ field: 'lines', code: 'too-many-lines' });
	else if (lines.filter((line) => line.share === 'rest').length !== 1)
		problems.push({ field: 'lines', code: 'rest-line' });
	return problems;
}

/** A number for the API: as short as it gets, without the two decimals
 *  that an amount always has. */
function plain(value: Amount): string {
	return toApi(value).replace(/\.?0+$/, '');
}

/**
 * The template as the API takes it, and for each of its lines the key of
 * the form's line, so that what the server says about "lines[1]" lands
 * on the right one. Only for a form that validateTemplate() has passed.
 */
export function toNewTemplate(form: TemplateForm): {
	template: Schemas['NewVoucherTemplate'];
	keys: number[];
} {
	const keys: number[] = [];
	const lines: Schemas['NewTemplateLine'][] = [];
	for (const line of form.lines) {
		if (isUnused(line)) continue;
		const sent: Schemas['NewTemplateLine'] = { account: line.account, share: line.share };
		if (line.share !== 'rest') {
			sent.side = line.side;
			sent.value = plain(parseAmount(line.value) ?? zero);
		}
		if (line.text.trim()) sent.text = line.text.trim();
		lines.push(sent);
		keys.push(line.key);
	}
	const template: Schemas['NewVoucherTemplate'] = { name: form.name.trim(), lines };
	if (form.text.trim()) template.text = form.text.trim();
	if (form.series) template.series = form.series;
	return { template, keys };
}

/** Where the server's "lines[1].value" is in the form. */
export function formFieldOfServer(field: string, keys: readonly number[]): string {
	const match = /^lines\[(\d+)\](?:\.(\w+))?$/.exec(field);
	if (!match) return field === 'name' || field === 'text' || field === 'series' ? field : 'lines';
	const key = keys[Number(match[1])];
	if (key === undefined) return 'lines';
	return `lines[${key}].${match[2] === 'value' ? 'value' : 'account'}`;
}

/** How a line gets its amount, in a few characters: "\u2212100 %", "250,00", "=". */
export function shareText(
	line: Pick<Schemas['TemplateLine'], 'share' | 'side' | 'value'>,
	show: (amount: Amount) => string
): string {
	if (line.share === 'rest') return '=';
	const sign = line.side === 'credit' ? '\u2212' : '';
	if (line.share === 'percent') return `${sign}${typedNumber(line.value)}\u00a0%`;
	return sign + show(fromApi(line.value ?? '0'));
}
