// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { formatApi } from '#lib/money.js';
import { numbers, word } from './typed';

/** A reminder as it is typed. */
export type ReminderForm = {
	date: string;
	due: string;
	fee: string;
	interest: boolean;
	text: string;
	/** The fee and the interest are what stands here; until then they are
	 *  left to the server, which goes by what the invoice said. */
	begun: boolean;
};

export const emptyReminder = (): ReminderForm => ({
	date: '',
	due: '',
	fee: '',
	interest: false,
	text: '',
	begun: false
});

/** Puts what the server suggests in the form, the first time. */
export function beginReminder(
	form: ReminderForm,
	worked: Schemas['ReminderWorkedOut'],
	language: 'sv' | 'en'
) {
	if (form.begun) return;
	form.fee = worked.fee ? formatApi(worked.fee, { language }) : '';
	form.interest = worked.periods.length > 0 || worked.remarks.includes('reference-rate.unknown');
	form.begun = true;
}

/** The reminder for the server, or the field that is no number. */
export function toNewReminder(form: ReminderForm): {
	reminder: Schemas['NewReminder'];
	problem: string;
} {
	let problem = '';
	const number = numbers((field) => (problem = field));
	const fee = number(form.fee, 'fee');
	return {
		reminder: {
			date: word(form.date),
			due: word(form.due),
			// An empty one says that there is none.
			fee: form.begun ? (fee ?? '') : undefined,
			interest: form.begun ? form.interest : undefined,
			text: word(form.text)
		},
		problem
	};
}

/** The days from the due date to @a now. */
export function daysLate(due: string, now: string): number {
	return Math.max(0, Math.round((Date.parse(now) - Date.parse(due)) / 86_400_000));
}
