// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { parseAmount, toApi } from '#lib/money.js';

/**
 * What is typed in the search field of the list of vouchers, as what the
 * server is asked for. One field takes all three:
 *
 *   A 12, A12, #12   a voucher number (one of the company's series, or
 *                    "#" for any series)
 *   1250,50  12 000  an amount, on either side
 *   anything else    a text, in the voucher's text or a line's
 *
 * A number alone is an amount: that is what is looked for most. To find
 * voucher number 12 whatever its series, "#12" says so. A word and a
 * number is a voucher number only if the word is one of the series:
 * "Faktura 12" is a text.
 */
export type VoucherSearch = { text?: string; voucher?: string; amount?: string };

export function parseSearch(input: string, series: readonly string[] = []): VoucherSearch {
	const typed = input.trim();
	if (typed === '') return {};
	const any = /^#\s*(\d{1,12})$/.exec(typed);
	if (any) return { voucher: any[1] };
	// With a space the series may have digits in it ("B2 7"); written
	// together, the series is the letters and the number the digits ("A12").
	const numbered =
		/^([A-Za-z][A-Za-z0-9]{0,7})\s+(\d{1,12})$/.exec(typed) ??
		/^([A-Za-z]{1,8})(\d{1,12})$/.exec(typed);
	const code = series.find((one) => one.toUpperCase() === numbered?.[1].toUpperCase());
	if (numbered && code) return { voucher: `${code} ${numbered[2]}` };
	// Digits with the signs of an amount: no letters.
	if (/^[-+\u2212]?[\d\s.,\u00a0]+$/.test(typed)) {
		const amount = parseAmount(typed);
		if (amount !== null) return { amount: toApi(amount < 0n ? -amount : amount) };
	}
	return { text: typed.slice(0, 200) };
}
