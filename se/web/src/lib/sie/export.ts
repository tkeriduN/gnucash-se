// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * The books of a fiscal year as a SIE file: what is chosen, and where the
 * file is. Design: docs/design/20-sie-export.md.
 */

import type { Schemas } from '#lib/api/client.js';

export type SieExport = Schemas['SieExport'];
export type FiscalYear = Schemas['FiscalYear'];

/** The types of file, the one with everything first. */
export const types = ['4', '1', '2', '3'] as const;
export type SieType = (typeof types)[number];

export type Choice = {
	/** The key of a fiscal year. */
	year: string;
	type: SieType;
	/** With the vouchers that are not posted. */
	preliminary: boolean;
};

/** What is asked of the server, as the API has it. */
export function query(choice: Choice): { year: string; type: SieType; preliminary?: boolean } {
	return {
		year: choice.year,
		type: choice.type,
		...(choice.preliminary ? { preliminary: true } : {})
	};
}

/** Where the file of a choice is. */
export function fileAddress(company: string, choice: Choice): string {
	const asked = new URLSearchParams({ year: choice.year, type: choice.type });
	if (choice.preliminary) asked.set('preliminary', 'true');
	return `/api/v1/companies/${encodeURIComponent(company)}/sie/export/file?${asked}`;
}

/** The year to begin with: the latest one that has ended, or else the
 *  latest one there is. @a years are in any order; @a today as a date. */
export function firstChoice(years: readonly FiscalYear[], today: string): string {
	const latest = years.toSorted((a, b) => b.start.localeCompare(a.start));
	return (latest.find((year) => year.end < today) ?? latest[0])?.key ?? '';
}
