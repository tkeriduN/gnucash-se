// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Small things about the second factor that have nothing to do with the
 * page they are shown on. Design: docs/design/22-sign-in.md, section 2.
 */

/** The server's QR code as something an <img> can show. The picture is
 *  the server's own, but as an image it is drawn and never run, whatever
 *  it holds. */
export function pictureOf(svg: string): string {
	return `data:image/svg+xml,${encodeURIComponent(svg)}`;
}

/** What was typed as a code, as the server wants it: a code from an app
 *  is six digits, which people type and paste with spaces in them; a
 *  recovery code is letters and digits in groups with hyphens between,
 *  which the server takes with or without them. */
export function tidyCode(typed: string): string {
	return typed.replace(/\s+/g, '');
}

/** The recovery codes as the text of a file or a note: one on each line,
 *  under a line that says what they are for. */
export function codesAsText(heading: string, codes: readonly string[]): string {
	return [heading, '', ...codes, ''].join('\n');
}
