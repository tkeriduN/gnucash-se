// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { toast } from 'svelte-sonner';
import { api, unwrap } from '#lib/api/client.js';
import { describeFailure } from '#lib/api/errors.js';
import { i18n } from '#lib/i18n/index.svelte.js';

/** Put a document on a voucher. If it cannot be done that is told, and the
 *  answer is false; the document is then where it was. */
export async function putOnVoucher(
	company: string,
	voucher: string,
	document: { id: string; name: string }
): Promise<boolean> {
	try {
		await unwrap(
			api.PUT('/companies/{company}/vouchers/{voucher}/documents/{document}', {
				params: { path: { company, voucher, document: document.id } }
			})
		);
		return true;
	} catch (error) {
		toast.error(`${i18n.t.documents.notLinked(document.name)} ${describeFailure(error).message}`);
		return false;
	}
}

/** Delete a document; told either way. */
export async function removeDocument(
	company: string,
	document: { id: string; name: string; etag: string }
): Promise<boolean> {
	try {
		await unwrap(
			api.DELETE('/companies/{company}/documents/{document}', {
				params: {
					path: { company, document: document.id },
					header: { 'If-Match': `"${document.etag}"` }
				}
			})
		);
		toast.success(i18n.t.documents.removed(document.name));
		return true;
	} catch (error) {
		toast.error(describeFailure(error).message);
		return false;
	}
}
