// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Dates of the books: always YYYY-MM-DD, with no time and no time zone.
 * They are compared and sorted as the text they are.
 */
export type IsoDate = string;

function pad(value: number): string {
	return String(value).padStart(2, '0');
}

export function isoDate(year: number, month: number, day: number): IsoDate {
	return `${String(year).padStart(4, '0')}-${pad(month)}-${pad(day)}`;
}

/** Today where the user is. */
export function today(now: Date = new Date()): IsoDate {
	return isoDate(now.getFullYear(), now.getMonth() + 1, now.getDate());
}

/** Whether the text is a date that exists. */
export function isDate(text: string): boolean {
	const match = /^(\d{4})-(\d{2})-(\d{2})$/.exec(text);
	if (!match) return false;
	const [year, month, day] = [Number(match[1]), Number(match[2]), Number(match[3])];
	const date = new Date(Date.UTC(year, month - 1, day));
	return (
		year >= 1 &&
		date.getUTCFullYear() === year &&
		date.getUTCMonth() === month - 1 &&
		date.getUTCDate() === day
	);
}

/**
 * The first day of the fiscal year that @a date is in, for a company
 * whose fiscal year starts on the month and day of @a start ("MM-DD").
 */
export function fiscalYearStart(date: IsoDate, start: string): IsoDate {
	const year = Number(date.slice(0, 4));
	const thisYear = `${date.slice(0, 4)}-${start}`;
	return date >= thisYear ? thisYear : `${String(year - 1).padStart(4, '0')}-${start}`;
}
