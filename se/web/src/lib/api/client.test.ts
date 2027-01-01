// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { afterEach, describe, expect, it } from 'vitest';
import {
	ApiError,
	createApi,
	idempotencyKey,
	setCsrfToken,
	setOrganisation,
	unwrap,
	whenSessionEnds
} from './client';

/* Outside a browser there is no page to ask relative to. */
const base = 'http://127.0.0.1:8123/api/v1';

/** A server that answers every request with what it is told to, and
 *  remembers what it was asked. */
function fakeServer(status: number, body?: unknown, contentType = 'application/json') {
	const requests: Request[] = [];
	const fetch = (input: RequestInfo | URL, init?: RequestInit) => {
		requests.push(new Request(input, init));
		return Promise.resolve(
			new Response(body === undefined ? null : JSON.stringify(body), {
				status,
				headers: body === undefined ? {} : { 'Content-Type': contentType }
			})
		);
	};
	return { api: createApi(fetch, base), requests };
}

afterEach(() => {
	setCsrfToken('');
	setOrganisation('');
	whenSessionEnds(() => {});
});

describe('the API client', () => {
	it('gives the answer of a request that went well', async () => {
		const { api, requests } = fakeServer(200, { status: 'ok' });
		expect(await unwrap(api.GET('/health'))).toEqual({ status: 'ok' });
		expect(new URL(requests[0].url).pathname).toBe('/api/v1/health');
	});

	it("turns a refusal into an error with the server's code and field", async () => {
		const { api } = fakeServer(
			422,
			{
				type: 'about:blank',
				title: 'Unprocessable Content',
				status: 422,
				code: 'voucher.unbalanced',
				detail: 'Debet och kredit är inte lika.',
				field: 'lines',
				request_id: 'r-1'
			},
			'application/problem+json'
		);
		const failure = await unwrap(
			api.POST('/companies/{company}/vouchers', {
				params: { path: { company: 'c' } },
				body: { date: '2026-01-15', lines: [] }
			})
		).catch((error: unknown) => error);
		expect(failure).toBeInstanceOf(ApiError);
		const error = failure as ApiError;
		expect([error.status, error.code, error.field, error.requestId]).toEqual([
			422,
			'voucher.unbalanced',
			'lines',
			'r-1'
		]);
		expect(error.detail).toBe('Debet och kredit är inte lika.');
	});

	it('says so when the server does not answer', async () => {
		const api = createApi(() => Promise.reject(new TypeError('Failed to fetch')), base);
		const error = (await unwrap(api.GET('/health')).catch((e: unknown) => e)) as ApiError;
		expect([error.status, error.code]).toEqual([0, 'network']);
	});

	it('copes with a refusal that is not JSON', async () => {
		const api = createApi(
			() => Promise.resolve(new Response('Bad Gateway', { status: 502 })),
			base
		);
		const error = (await unwrap(api.GET('/health')).catch((e: unknown) => e)) as ApiError;
		expect([error.status, error.code]).toEqual([502, 'unknown']);
	});

	it('sends the CSRF value with what changes something, and only then', async () => {
		const { api, requests } = fakeServer(200, { items: [] });
		setCsrfToken('secret-value');
		await api.GET('/companies');
		await api.POST('/companies/{company}/series', {
			params: { path: { company: 'c' } },
			body: { code: 'B' }
		});
		await api.DELETE('/session');
		expect(requests.map((request) => request.headers.get('X-GCSE-CSRF'))).toEqual([
			null,
			'secret-value',
			'secret-value'
		]);
		// Without a session there is no value to send.
		setCsrfToken('');
		await api.DELETE('/session');
		expect(requests[3].headers.get('X-GCSE-CSRF')).toBeNull();
	});

	it('says which organisation it asks in, once one is chosen', async () => {
		const { api, requests } = fakeServer(200, { items: [] });
		await api.GET('/users');
		setOrganisation('andra-byran');
		await api.GET('/users');
		await api.DELETE('/session');
		setOrganisation('');
		await api.GET('/users');
		expect(requests.map((request) => request.headers.get('X-GCSE-Organisation'))).toEqual([
			null,
			'andra-byran',
			'andra-byran',
			null
		]);
	});

	it('tells the session when the server no longer knows it', async () => {
		let ended = 0;
		whenSessionEnds(() => ended++);
		const gone = fakeServer(401, {
			type: 'about:blank',
			title: '',
			status: 401,
			code: 'session.ended'
		});
		await unwrap(gone.api.GET('/companies')).catch(() => {});
		expect(ended).toBe(1);
		// Not being allowed is not the end of the session.
		const forbidden = fakeServer(403, {
			type: 'about:blank',
			title: '',
			status: 403,
			code: 'auth.forbidden'
		});
		await unwrap(forbidden.api.GET('/companies')).catch(() => {});
		expect(ended).toBe(1);
	});

	it('makes a new key for each thing it creates', () => {
		const keys = new Set(Array.from({ length: 20 }, idempotencyKey));
		expect(keys.size).toBe(20);
		for (const key of keys) expect(key).toMatch(/^[A-Za-z0-9._~-]{8,128}$/);
	});
});
