// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { i18n } from '#lib/i18n/index.svelte.js';
import { ApiError } from './client';

/**
 * What to tell the user about something that went wrong: the text for
 * the server's code in the user's language, and the field it is about.
 */
export type Failure = {
	message: string;
	/** The part of the request that is wrong, e.g. "name" or "lines[2].amount"; "" if none. */
	field: string;
	/** Someone else changed the resource first: what is shown is out of date. */
	conflict: boolean;
};

/* The engine's own refusals carry its reason, in the company's language,
 * and no finer code; the reason is shown after the heading. */
const withDetail = new Set([
	'lock.refused',
	'correction.refused',
	'fiscal-year.refused',
	'voucher.refused',
	'vat.posting-refused',
	'vat.check-failed'
]);

export function describeFailure(error: unknown): Failure {
	if (!(error instanceof ApiError))
		return { message: i18n.error(undefined), field: '', conflict: false };
	let message = i18n.error(error.code);
	if (withDetail.has(error.code) && error.detail) message += ` ${error.detail}`;
	return { message, field: error.field, conflict: error.status === 412 };
}
