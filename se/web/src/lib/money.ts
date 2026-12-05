// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Amounts. In the API an amount is a decimal number as text ("1234.50"),
 * never a JSON number; here it is a whole number of millionths, which is
 * as fine as the API goes. Nothing is ever a floating point number.
 */
export type Amount = bigint;

const scale = 1_000_000n;
const decimals = 6;

export const zero: Amount = 0n;

/** The amount of the API's text; what the server sends is always right. */
export function fromApi(text: string): Amount {
	const amount = parseParts(text.startsWith('-') ? text.slice(1) : text);
	if (amount === null) throw new Error(`not an amount: ${text}`);
	return text.startsWith('-') ? -amount : amount;
}

/** The API's text for an amount: at least two decimals, no more than needed. */
export function toApi(amount: Amount): string {
	const negative = amount < 0n;
	const absolute = negative ? -amount : amount;
	const whole = absolute / scale;
	let fraction = (absolute % scale).toString().padStart(decimals, '0').replace(/0+$/, '');
	if (fraction.length < 2) fraction = fraction.padEnd(2, '0');
	return `${negative ? '-' : ''}${whole}.${fraction}`;
}

function parseParts(text: string): Amount | null {
	const match = /^(\d+)(?:\.(\d{1,6}))?$/.exec(text);
	if (!match) return null;
	return BigInt(match[1]) * scale + BigInt((match[2] ?? '').padEnd(decimals, '0'));
}

/**
 * What a person typed, as an amount; null if it is not one. Spaces are
 * taken out, and a comma or a point is the decimal sign: "12 000,50",
 * "12000.5", "-99" and "−99" are all amounts. Where both signs are used,
 * or one of them several times, the last one is the decimal sign and the
 * others group thousands ("1.234.567,89", "1,234,567.89").
 */
export function parseAmount(input: string): Amount | null {
	let text = input.replace(/[\s\u00a0\u202f]/g, '');
	if (text === '') return null;
	let negative = false;
	if (/^[-\u2212]/.test(text)) {
		negative = true;
		text = text.slice(1);
	} else if (text.startsWith('+')) text = text.slice(1);

	const signs = text.replace(/\d/g, '');
	if (signs.length > 1) {
		if (new Set(signs).size === 1) {
			// One sign, several times: it groups thousands, and there are no decimals.
			if (!/^\d{1,3}([.,]\d{3})+$/.test(text)) return null;
			text = text.replace(/[.,]/g, '');
		} else {
			// Both signs: the last one is the decimal sign, once; the other
			// groups thousands before it.
			const last = Math.max(text.lastIndexOf(','), text.lastIndexOf('.'));
			const grouped = text.slice(0, last);
			if (grouped.includes(text[last]) || !/^\d{1,3}([.,]\d{3})*$/.test(grouped)) return null;
			text = grouped.replace(/[.,]/g, '') + '.' + text.slice(last + 1);
		}
	} else text = text.replace(',', '.');

	if (text.startsWith('.')) text = '0' + text;
	if (text.endsWith('.')) text = text.slice(0, -1);
	const amount = parseParts(text);
	if (amount === null) return null;
	return negative ? -amount : amount;
}

export type AmountFormat = {
	/** 'sv': "12 000,50"; 'en': "12,000.50". */
	language?: 'sv' | 'en';
	/** At least this many decimals (and as many more as the amount has). */
	decimals?: number;
};

/**
 * The amount for people to read: thousands grouped, the decimal sign of
 * the language, a real minus sign. The spaces do not break, so that an
 * amount is never split over two lines.
 */
export function formatAmount(amount: Amount, format: AmountFormat = {}): string {
	const { language = 'sv', decimals: least = 2 } = format;
	const negative = amount < 0n;
	const absolute = negative ? -amount : amount;
	const whole = (absolute / scale).toString();
	let fraction = (absolute % scale).toString().padStart(decimals, '0').replace(/0+$/, '');
	if (fraction.length < least) fraction = fraction.padEnd(least, '0');
	const grouped = whole.replace(/\B(?=(\d{3})+$)/g, language === 'sv' ? '\u00a0' : ',');
	const sign = language === 'sv' ? ',' : '.';
	return `${negative ? '\u2212' : ''}${grouped}${fraction ? sign + fraction : ''}`;
}

/** The API's amount, for people to read. */
export function formatApi(text: string, format: AmountFormat = {}): string {
	return formatAmount(fromApi(text), format);
}

export function sum(amounts: Iterable<Amount>): Amount {
	let total = zero;
	for (const amount of amounts) total += amount;
	return total;
}
