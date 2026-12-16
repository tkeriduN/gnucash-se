// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { ApiError, csrfHeader, refusal, type Schemas } from '#lib/api/client.js';

/** A file on its way to the server. */
export type Sending = {
	/** The document once it is there, or an ApiError. */
	document: Promise<Schemas['Document']>;
	/** Stop sending. The promise is then refused, as when the network fails. */
	stop: () => void;
};

/**
 * Send a file as it is: the body of the request is the file. Not through
 * `api`, because fetch does not say how much of a body has been sent, and
 * XMLHttpRequest does.
 */
export function sendFile(
	company: string,
	file: Blob,
	options: {
		name: string;
		/** The voucher to put it on at once; otherwise it is in the inbox. */
		voucher?: string;
		/** The same key when the same file is sent again after a failure. */
		key: string;
		/** How much has been sent, from 0 to 1. */
		onprogress?: (sent: number) => void;
	}
): Sending {
	const query = new URLSearchParams({ name: options.name });
	if (options.voucher) query.set('voucher', options.voucher);
	const request = new XMLHttpRequest();
	const document = new Promise<Schemas['Document']>((settle, refuse) => {
		request.upload.onprogress = (event) => {
			if (event.lengthComputable && event.total > 0)
				options.onprogress?.(event.loaded / event.total);
		};
		request.onload = () => {
			let body: unknown;
			try {
				body = JSON.parse(request.responseText);
			} catch {
				body = undefined;
			}
			if (request.status === 201) settle(body as Schemas['Document']);
			else refuse(refusal(request.status, body));
		};
		request.onerror = () => refuse(new ApiError(0));
		request.onabort = () => refuse(new ApiError(0));
		request.open('POST', `/api/v1/companies/${encodeURIComponent(company)}/documents?${query}`);
		request.setRequestHeader('Content-Type', 'application/octet-stream');
		request.setRequestHeader('Idempotency-Key', options.key);
		for (const [name, value] of Object.entries(csrfHeader())) request.setRequestHeader(name, value);
		request.send(file);
	});
	return { document, stop: () => request.abort() };
}
