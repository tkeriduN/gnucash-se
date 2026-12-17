// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import type { IsoDate } from '#lib/dates.js';

export type VatPeriod = Schemas['VatPeriod'];
export type VatReport = Schemas['VatReport'];
export type VatSection = Schemas['VatSection'];
export type VatReportBox = Schemas['VatReportBox'];

/** The months that a period spans, for people to read: "mars 2026",
 *  "januari–mars 2026", "maj 2025–april 2026". */
export function periodName(
	period: { start: IsoDate; end: IsoDate },
	language: 'sv' | 'en'
): string {
	const day = (date: IsoDate) => new Date(`${date}T00:00:00Z`);
	return new Intl.DateTimeFormat(language === 'sv' ? 'sv-SE' : 'en-GB', {
		month: 'long',
		year: 'numeric',
		timeZone: 'UTC'
	}).formatRange(day(period.start), day(period.end));
}

/** The parts of the form in the order that they are shown: what is sold,
 *  what is bought, what is imported, and what it comes to. */
const order: readonly VatSection[] = [
	'sales',
	'output',
	'purchases',
	'purchases-output',
	'import',
	'import-output',
	'exempt',
	'input',
	'total'
];

/** The boxes of a report under the parts of the form. A part without
 *  boxes is left out; the boxes keep their order. */
export function bySection(
	boxes: readonly VatReportBox[]
): { section: VatSection; boxes: VatReportBox[] }[] {
	return order
		.map((section) => ({ section, boxes: boxes.filter((box) => box.section === section) }))
		.filter((part) => part.boxes.length > 0);
}

/** Whether a box has anything in it to show. */
export function isUsed(box: VatReportBox): boolean {
	return box.number === '49' || box.accounts.length > 0 || box.declared !== '0';
}

/** The return that holds: the last one that was made. */
export function lastReturn(period: VatPeriod): Schemas['VatReturn'] | undefined {
	return period.returns.at(-1);
}

/** The periods that a voucher can be said to belong to: those that have
 *  been reported, the latest first. */
export function reportedPeriods(periods: readonly VatPeriod[]): VatPeriod[] {
	return periods.filter((period) => period.state !== 'open').reverse();
}

/** The period to take care of next: the first one that has ended and is
 *  not reported as the books are now, or else the one that it is today. */
export function nextPeriod(periods: readonly VatPeriod[]): VatPeriod | undefined {
	return (
		periods.find((period) => period.ended && period.state !== 'reported') ??
		periods.find((period) => !period.ended)
	);
}

/** Where the file of a period is: that of a return, or a draft. */
export function fileAddress(company: string, period: string, number?: number): string {
	const path = `/api/v1/companies/${encodeURIComponent(company)}/vat/periods/${encodeURIComponent(period)}/file`;
	return number === undefined ? path : `${path}?return=${number}`;
}
