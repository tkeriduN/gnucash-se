// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { ApiError } from '#lib/api/client.js';
import { fetchPdf, pdfAddress, pdfUrl } from './pdf';

describe('pdfAddress', () => {
	it('names the report, its query, the format and the language', () => {
		expect(
			pdfAddress(
				'/reports/balance',
				{ from: '2026-01-01', to: '2026-12-31', posted: true, compare: undefined, layout: '' },
				'sv'
			)
		).toBe('/reports/balance?from=2026-01-01&to=2026-12-31&posted=true&format=pdf&language=sv');
	});
	it('is what the gateway takes as an attachment', () => {
		// Plain segments, and a query of letters, digits and = & _ . ~ : , % + -.
		const address = pdfAddress('/reports/ledger', { account: 'a b/c', posted: false }, 'en');
		expect(address).toMatch(/^(\/[A-Za-z0-9._-]+)+\?[A-Za-z0-9=&_.~:,%+-]+$/);
	});
});

describe('pdfUrl', () => {
	it('is below the company in the API', () => {
		expect(pdfUrl('c1', '/reports/result?format=pdf')).toBe(
			'/api/v1/companies/c1/reports/result?format=pdf'
		);
	});
});

describe('fetchPdf', () => {
	it('gives the file', async () => {
		const pdf = await fetchPdf('/x', async () =>
			Promise.resolve(new Response('%PDF-1.7', { headers: { 'Content-Type': 'application/pdf' } }))
		);
		expect(await pdf.text()).toBe('%PDF-1.7');
	});
	it('throws what the server refused it with', async () => {
		const refused = fetchPdf('/x', async () =>
			Promise.resolve(
				new Response(JSON.stringify({ status: 422, code: 'report.too-large' }), { status: 422 })
			)
		);
		await expect(refused).rejects.toMatchObject({ status: 422, code: 'report.too-large' });
	});
	it('throws status 0 when there is no answer', async () => {
		const lost = fetchPdf('/x', () => Promise.reject(new TypeError('offline')));
		await expect(lost).rejects.toBeInstanceOf(ApiError);
		await expect(lost).rejects.toMatchObject({ status: 0 });
	});
});
