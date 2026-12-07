// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { addDays, fiscalYearStart, isDate, isoDate, type IsoDate } from '#lib/dates.js';

/**
 * The period of a report and what it counts: kept in the address of the
 * page, so that a report can be linked to, reloaded and stepped back to
 * as it was.
 */
export type Period = { from: IsoDate; to: IsoDate };

export type ReportQuery = Period & {
	/** Vouchers that are not posted are counted too. */
	drafts: boolean;
};

/** The fiscal year that @a date is in, for a year that starts on "MM-DD". */
export function fiscalYearOf(date: IsoDate, start: string): Period {
	const from = fiscalYearStart(date, start);
	const next = `${String(Number(from.slice(0, 4)) + 1).padStart(4, '0')}-${start}`;
	return { from, to: addDays(next, -1) };
}

/** The calendar month that @a date is in. */
export function monthOf(date: IsoDate): Period {
	const year = Number(date.slice(0, 4));
	const month = Number(date.slice(5, 7));
	const next = month === 12 ? isoDate(year + 1, 1, 1) : isoDate(year, month + 1, 1);
	return { from: isoDate(year, month, 1), to: addDays(next, -1) };
}

/** The calendar month before the one that @a date is in. */
export function monthBefore(date: IsoDate): Period {
	return monthOf(addDays(monthOf(date).from, -1));
}

/** What the address says, and @a fallback for what it does not say (or
 *  says wrong). A period that ends before it begins is the fallback too. */
export function readQuery(params: Pick<URLSearchParams, 'get'>, fallback: Period): ReportQuery {
	const from = params.get('from') ?? '';
	const to = params.get('to') ?? '';
	const valid = isDate(from) && isDate(to) && from <= to;
	return {
		from: valid ? from : fallback.from,
		to: valid ? to : fallback.to,
		drafts: params.get('drafts') === '1'
	};
}

/** The part of an address that says the query, and whatever else the
 *  view keeps there (an account, say). Empty values are left out. */
export function writeQuery(query: ReportQuery, more: Record<string, string> = {}): string {
	const params = new URLSearchParams({ from: query.from, to: query.to });
	if (query.drafts) params.set('drafts', '1');
	for (const [name, value] of Object.entries(more)) if (value) params.set(name, value);
	return `?${params.toString()}`;
}

/** What to send as "posted": only what is posted, unless drafts are asked for. */
export function postedParameter(query: ReportQuery): { posted?: boolean } {
	return query.drafts ? {} : { posted: true };
}
