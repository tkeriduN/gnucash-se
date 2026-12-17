// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Books } from './books';
import { emptyLine, isEmptyLine, type Draft } from './draft';

/** What was being written when the page was left, if anything was. */
export function keptDraft(key: string, books: Books): Draft | null {
	try {
		const text = sessionStorage.getItem(key);
		if (!text) return null;
		const kept = JSON.parse(text) as Draft;
		if (!Array.isArray(kept.lines) || typeof kept.date !== 'string') return null;
		const lines = kept.lines.map((line) => ({ ...emptyLine(), ...line, key: emptyLine().key }));
		if (!kept.text?.trim() && lines.every(isEmptyLine)) return null;
		return {
			date: kept.date,
			series: books.series.some((one) => one.code === kept.series)
				? kept.series
				: books.defaultSeries,
			text: kept.text ?? '',
			...(kept.vatPeriod ? { vatPeriod: kept.vatPeriod } : {}),
			lines
		};
	} catch {
		return null;
	}
}

/** Keep it in the browser, for as long as the tab is open. */
export function keepDraft(key: string, draft: Draft) {
	try {
		sessionStorage.setItem(key, JSON.stringify(draft));
	} catch {
		// Not kept, then.
	}
}
