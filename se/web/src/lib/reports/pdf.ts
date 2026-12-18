// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { ApiError, refusal } from '#lib/api/client.js';

/**
 * A report as PDF: its address below the company's, which is also what a
 * message names as its attachment, and the file itself. The server sets
 * the PDF (design 15); the browser only shows or saves it.
 */
export type ReportParams = Record<string, string | boolean | undefined>;

/** The address of a report as PDF below the company's own, e.g.
 *  "/reports/balance?from=2026-01-01&to=2026-12-31&format=pdf&language=sv".
 *  Empty and absent values are left out. */
export function pdfAddress(path: string, params: ReportParams, language: string): string {
	const query = new URLSearchParams();
	for (const [name, value] of Object.entries(params))
		if (value !== undefined && value !== '') query.set(name, String(value));
	query.set('format', 'pdf');
	query.set('language', language);
	return `${path}?${query.toString()}`;
}

/** Where the browser fetches the PDF at @a address of the company. */
export function pdfUrl(companyId: string, address: string): string {
	return `/api/v1/companies/${encodeURIComponent(companyId)}${address}`;
}

/** The PDF, or an ApiError: what the server refused it with (a report
 *  that is too large, a server without Typst), or status 0. */
export async function fetchPdf(url: string, fetcher: typeof fetch = fetch): Promise<Blob> {
	let response: Response;
	try {
		response = await fetcher(url, {
			credentials: 'same-origin',
			headers: { Accept: 'application/pdf' }
		});
	} catch {
		throw new ApiError(0);
	}
	if (response.ok) return response.blob();
	let body: unknown = {};
	try {
		body = await response.json();
	} catch {
		// No problem in the body: the status alone, then.
	}
	throw refusal(response.status, body);
}
