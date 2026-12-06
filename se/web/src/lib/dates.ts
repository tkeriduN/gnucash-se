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

/** The date @a days later (or, negative, earlier). */
export function addDays(date: IsoDate, days: number): IsoDate {
	const [year, month, day] = date.split('-').map(Number);
	const moved = new Date(Date.UTC(year, month - 1, day + days));
	return isoDate(moved.getUTCFullYear(), moved.getUTCMonth() + 1, moved.getUTCDate());
}

/** A point in time as date, hour and minute, in the time of the one who reads. */
export function localMoment(time: string): string {
	const at = new Date(time);
	const two = (value: number) => String(value).padStart(2, '0');
	return (
		`${at.getFullYear()}-${two(at.getMonth() + 1)}-${two(at.getDate())} ` +
		`${two(at.getHours())}:${two(at.getMinutes())}`
	);
}

/**
 * What a person typed in a date field, as a date; null if it is not one.
 * Besides a whole date (2026-01-15, 20260115, 260115) there are short
 * forms, read against @a base (the date the field had, or today):
 *
 *   15       the 15th of the base's month
 *   15/1     the 15th of January in the base's year (also 15.1)
 *   0115     January 15 in the base's year (month, then day)
 *   +  -     the day after and the day before; +3 and -3 three days
 */
export function parseDateInput(input: string, base: IsoDate): IsoDate | null {
	const text = input.trim();
	const baseYear = Number(base.slice(0, 4));
	const baseMonth = Number(base.slice(5, 7));
	const made = (year: number, month: number, day: number) => {
		const date = isoDate(year, month, day);
		return isDate(date) ? date : null;
	};
	let match: RegExpExecArray | null;
	if ((match = /^([+-])(\d{0,3})$/.exec(text)))
		return addDays(base, (match[1] === '+' ? 1 : -1) * Number(match[2] || '1'));
	if ((match = /^(\d{4})-(\d{1,2})-(\d{1,2})$/.exec(text)))
		return made(Number(match[1]), Number(match[2]), Number(match[3]));
	if ((match = /^(\d{4})(\d{2})(\d{2})$/.exec(text)))
		return made(Number(match[1]), Number(match[2]), Number(match[3]));
	if ((match = /^(\d{2})(\d{2})(\d{2})$/.exec(text)))
		return made(2000 + Number(match[1]), Number(match[2]), Number(match[3]));
	if ((match = /^(\d{2})(\d{2})$/.exec(text)))
		return made(baseYear, Number(match[1]), Number(match[2]));
	if ((match = /^(\d{1,2})[/.](\d{1,2})$/.exec(text)))
		return made(baseYear, Number(match[2]), Number(match[1]));
	if ((match = /^(\d{1,2})$/.exec(text))) return made(baseYear, baseMonth, Number(match[1]));
	return null;
}
