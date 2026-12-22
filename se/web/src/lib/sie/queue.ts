// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Several SIE files that are imported one after the other: the years of a
 * company, the oldest first. What year a file is for and whose it is, is
 * read here, to put the files in order; everything else about them is the
 * server's to say, one file at a time, when it is that file's turn.
 */

import { addDays, isDate, type IsoDate } from '#lib/dates.js';

/** What a file says of itself. */
export type Glance = {
	start?: IsoDate;
	end?: IsoDate;
	organisationNumber?: string;
	/** It has balances, and so is the books of a company for a year. A file
	 *  of vouchers from another system may be one of many for a year. */
	books: boolean;
};

/** Why a file is not among those that are imported. */
export type LeftOut = 'other-company' | 'same-year' | 'year-missing' | 'too-large' | 'unreadable';

export type Entry = Glance & {
	key: number;
	name: string;
	file: Blob;
	state: 'waiting' | 'current' | 'done' | 'left-out';
	reason?: LeftOut;
	/** The number of the import, once it is made. */
	number?: number;
};

const dateOf = (text: string): IsoDate | undefined => {
	const date = `${text.slice(0, 4)}-${text.slice(4, 6)}-${text.slice(6)}`;
	return isDate(date) ? date : undefined;
};

/** The year and the organisation number in a SIE file. They are digits,
 *  which are the same in every character set that the files come in. */
export function glance(content: ArrayBuffer): Glance {
	const text = new TextDecoder('windows-1252').decode(content);
	const year = /^[ \t]*#RAR[ \t]+"?0"?[ \t]+"?(\d{8})"?[ \t]+"?(\d{8})"?/im.exec(text);
	const number = /^[ \t]*#ORGNR[ \t]+"?([\d-]+)"?/im.exec(text);
	return {
		start: year ? dateOf(year[1]) : undefined,
		end: year ? dateOf(year[2]) : undefined,
		organisationNumber: number?.[1],
		books: /^[ \t]*#(?:IB|UB|RES)[ \t]/im.test(text)
	};
}

/* The ten digits, however the number is written: with a century or a
 * hyphen, or without. */
const lastTen = (number: string | undefined) => (number ?? '').replace(/\D/g, '').slice(-10);

/**
 * The files in the order that they are imported in: by year, and those
 * that do not say a year last, by name. One of another company than the
 * company here (or than the first file, if that has no number yet) is left
 * out. Of books there is one file for a year; and when a year is missing in
 * between, the files after it are left out: they do not follow on what is
 * there.
 */
export function lineUp(entries: readonly Entry[], ours: string | undefined): Entry[] {
	const sorted = entries.toSorted(
		(a, b) =>
			(a.start ?? '9999').localeCompare(b.start ?? '9999') || a.name.localeCompare(b.name, 'sv')
	);
	let whose = lastTen(ours);
	let last: Entry | undefined;
	let broken = false;
	return sorted.map((entry) => {
		const leave = (reason: LeftOut): Entry => ({ ...entry, state: 'left-out', reason });
		if (entry.state === 'left-out') return entry;
		const theirs = lastTen(entry.organisationNumber);
		if (whose && theirs && theirs !== whose) return leave('other-company');
		if (entry.books && entry.start && last?.start) {
			if (entry.start <= (last.end ?? last.start)) return leave('same-year');
			if (broken || (last.end && entry.start !== addDays(last.end, 1))) {
				broken = true;
				return leave('year-missing');
			}
		}
		whose ||= theirs;
		if (entry.books && entry.start) last = entry;
		return entry;
	});
}

/** The next file in turn; nothing when there is none. */
export function nextOf(entries: readonly Entry[]): Entry | undefined {
	return entries.find((one) => one.state === 'waiting');
}
