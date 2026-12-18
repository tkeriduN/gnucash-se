// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * The recipients of a message as they are typed: separated by commas, as
 * an e-mail field with several addresses has them, or by semicolons, spaces
 * and line breaks, as they are often pasted. The server checks each one.
 */
export function splitRecipients(typed: string): string[] {
	return typed
		.split(/[,;\s]+/)
		.map((address) => address.trim())
		.filter((address) => address !== '');
}

/** The index of the recipient that a field such as "to[2]" names, or -1. */
export function recipientIndex(field: string): number {
	const found = /^to\[(\d+)\]$/.exec(field);
	return found ? Number(found[1]) : -1;
}
