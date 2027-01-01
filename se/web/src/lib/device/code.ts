// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * The short code that a program shows when it asks to be let in
 * (`gcse login`). Design: docs/design/22-sign-in.md, section 5.
 */

/** The letters that a code is made of: none that is taken for another or
 *  for a digit. */
const letters = 'BCDFGHJKLMNPQRSTVWXZ';

/** What was typed, as the code is written: its letters in upper case, in
 *  two groups with a hyphen between. People type it in lower case, with
 *  spaces, and paste it with what was around it. */
export function tidyCode(typed: string): string {
	const kept = [...typed.toUpperCase()].filter((one) => /[A-Z]/.test(one)).join('');
	return kept.length > 4 ? `${kept.slice(0, 4)}-${kept.slice(4)}` : kept;
}

/** Whether the text is a code as the server makes them. One that is not is
 *  never sent: it would only be counted as a wrong guess. */
export function isCode(text: string): boolean {
	const kept = text.replace('-', '');
	return kept.length === 8 && [...kept].every((one) => letters.includes(one));
}
