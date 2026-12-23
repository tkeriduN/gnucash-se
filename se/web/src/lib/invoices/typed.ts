// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { parseAmount, toApi } from '#lib/money.js';

/** What stands in a field, for the server: nothing if nothing does. */
export const word = (text: string): string | undefined => text.trim() || undefined;

/** Reads numbers as they are typed; @a wrong is told of a field that is
 *  none. */
export function numbers(wrong: (field: string) => void) {
	return (text: string, field: string): string | undefined => {
		if (text.trim() === '') return undefined;
		const amount = parseAmount(text);
		if (amount === null) {
			wrong(field);
			return undefined;
		}
		return toApi(amount);
	};
}
