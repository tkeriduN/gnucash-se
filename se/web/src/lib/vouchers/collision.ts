// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { parseAmount } from '#lib/money.js';
import { isEmptyLine, lineAmount, type Draft, type DraftLine } from './draft';

/**
 * Two people changed the same voucher: what each of them changed, held
 * against what both started from, and what the voucher is when the one's
 * changes are put on top of the other's.
 * Design: docs/design/21-real-time.md, section 4.
 */

/** The parts of a voucher that are held against each other. The lines are
 *  one part: a voucher has to balance, and half of one's lines with half
 *  of another's would not. */
export const parts = ['date', 'series', 'text', 'vatPeriod', 'lines'] as const;
export type Part = (typeof parts)[number];

const amountText = (typed: string) => {
	const amount = parseAmount(typed.trim());
	return amount === null ? typed.trim() : amount.toString();
};

/* What a line says, in a form that two lines which say the same share. */
function lineSays(line: DraftLine): string {
	const amount = lineAmount(line);
	return JSON.stringify([
		line.account,
		amount === null ? [amountText(line.debit), amountText(line.credit)] : amount.toString(),
		line.text.trim(),
		amountText(line.foreign),
		line.objects ?? []
	]);
}

/** What a part of a draft says, to hold against the same part of another. */
export function says(draft: Draft, part: Part): string {
	switch (part) {
		case 'lines':
			return JSON.stringify(
				draft.lines.filter((line) => !isEmptyLine(line)).map((line) => lineSays(line))
			);
		case 'vatPeriod':
			return draft.vatPeriod ?? '';
		case 'text':
			return draft.text.trim();
		default:
			return draft[part];
	}
}

/** The parts in which two versions say different things. */
export function differing(one: Draft, other: Draft): Part[] {
	return parts.filter((part) => says(one, part) !== says(other, part));
}

export type Collision = {
	/** What the other one changed, of what both started from. */
	theirs: Part[];
	/** What was changed here. */
	mine: Part[];
	/** What both changed, to different things: where one of them gives way. */
	both: Part[];
};

/**
 * @a base is what the form was opened with, @a mine what it says now and
 * @a theirs what is stored now.
 */
export function collision(base: Draft, mine: Draft, theirs: Draft): Collision {
	const changedThere = differing(base, theirs);
	const changedHere = differing(base, mine);
	return {
		theirs: changedThere,
		mine: changedHere,
		both: changedHere.filter(
			(part) => changedThere.includes(part) && says(mine, part) !== says(theirs, part)
		)
	};
}

/**
 * My changes on top of theirs: their version, with the parts that were
 * changed here as they are here. It is saved as a change of their version.
 */
export function onTop(base: Draft, mine: Draft, theirs: Draft): Draft {
	const changedHere = new Set(differing(base, mine));
	return {
		id: theirs.id,
		etag: theirs.etag,
		date: changedHere.has('date') ? mine.date : theirs.date,
		series: changedHere.has('series') ? mine.series : theirs.series,
		text: changedHere.has('text') ? mine.text : theirs.text,
		vatPeriod: changedHere.has('vatPeriod') ? mine.vatPeriod : theirs.vatPeriod,
		lines: changedHere.has('lines') ? mine.lines : theirs.lines
	};
}
