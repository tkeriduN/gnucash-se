// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';

/** Where a file that was added is already: a voucher, or the inbox. */
export type SameFile = {
	/** The document that has the same file. */
	document: string;
	/** The voucher that has it, if one does. */
	voucher?: string;
	/** The voucher's number and date, or in the inbox the file's name. */
	label: string;
};

/**
 * Where the file of @a document is already, so that a receipt is not
 * entered twice without anyone noticing. At most three places are named.
 * Nothing is said if it cannot be read: the document is there all the same.
 */
export async function sameFiles(
	company: string,
	document: Schemas['Document']
): Promise<SameFile[]> {
	const found: SameFile[] = [];
	for (const id of (document.same_file ?? []).slice(0, 3)) {
		try {
			const other = await unwrap(
				api.GET('/companies/{company}/documents/{document}', {
					params: { path: { company, document: id } }
				})
			);
			if (other.vouchers.length === 0) found.push({ document: id, label: other.name });
			for (const voucher of other.vouchers)
				found.push({
					document: id,
					voucher: voucher.id,
					label: [voucher.voucher, voucher.date, voucher.text].filter(Boolean).join(' ')
				});
		} catch {
			// Gone in the meantime, perhaps.
		}
	}
	return found.slice(0, 3);
}
