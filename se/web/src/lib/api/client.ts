// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import createClient, { type Middleware } from 'openapi-fetch';
import type { components, paths } from './schema';

/**
 * The one way from the web client to the books: API v1, with the types
 * that are generated from se/api/openapi.yaml (npm run api).
 */
export type Schemas = components['schemas'];

/** A refusal from the server, or no answer at all (status 0). */
export class ApiError extends Error {
	readonly status: number;
	/** The server's stable code; what the client acts on and translates. */
	readonly code: string;
	/** The server's own words, in the company's language. */
	readonly detail: string;
	/** The part of the request that is wrong, e.g. "lines[2].amount". */
	readonly field: string;
	readonly requestId: string;

	constructor(status: number, problem: Partial<Schemas['Problem']> = {}) {
		super(problem.code ?? `HTTP ${status}`);
		this.name = 'ApiError';
		this.status = status;
		this.code = problem.code ?? (status === 0 ? 'network' : 'unknown');
		this.detail = problem.detail ?? '';
		this.field = problem.field ?? '';
		this.requestId = problem.request_id ?? '';
	}
}

/** The value that the session gave for requests that change something. */
let csrfToken = '';
export function setCsrfToken(token: string) {
	csrfToken = token;
}

/** The header that a request which changes something has to have when the
 *  browser is let in by a cookie; for what is not sent through `api`. */
export function csrfHeader(): Record<string, string> {
	return {
		...(csrfToken ? { 'X-GCSE-CSRF': csrfToken } : {}),
		...(windowName ? { 'X-GCSE-Client': windowName } : {})
	};
}

/** What this window calls itself (src/lib/live): sent with every request,
 *  so that what the request changes is told with it. */
let windowName = '';
export function setWindowName(name: string) {
	windowName = name;
}

/** The organisation that what belongs to no company is asked in: its short
 *  name, or nothing for the user's own (their home). A user who is in
 *  several chooses; the server looks at it with every request, and takes
 *  it from nobody who is not a member. */
let organisation = '';
export function setOrganisation(shortName: string) {
	organisation = shortName;
}

/** Called when the server says that the session is over. */
let onSessionEnded: () => void = () => {};
export function whenSessionEnds(handler: () => void) {
	onSessionEnded = handler;
}

const middleware: Middleware = {
	onRequest({ request }) {
		// With a session cookie the server takes a change only from its own
		// page, which shows it by sending back the value it was given.
		if (request.method !== 'GET' && request.method !== 'HEAD' && csrfToken)
			request.headers.set('X-GCSE-CSRF', csrfToken);
		if (windowName) request.headers.set('X-GCSE-Client', windowName);
		if (organisation) request.headers.set('X-GCSE-Organisation', organisation);
		return request;
	}
};

/** A client for the API. The arguments are for tests; the usual client asks
 *  the server that the page came from, with the browser's own fetch. */
export function createApi(fetch?: typeof globalThis.fetch, baseUrl = '/api/v1') {
	// Typed for the JSON answers alone: a report that can also come as a PDF
	// is fetched as a file by its address, not through the client.
	const client = createClient<paths, 'application/json' | 'application/problem+json'>({
		baseUrl,
		credentials: 'same-origin',
		fetch
	});
	client.use(middleware);
	return client;
}

export const api = createApi();

type Outcome<T> = { data?: T; error?: unknown; response: Response };

/** The answer, or an ApiError: every call goes through here. */
export async function unwrap<T>(call: Promise<Outcome<T>>): Promise<T> {
	let outcome: Outcome<T>;
	try {
		outcome = await call;
	} catch {
		throw new ApiError(0);
	}
	const { data, error, response } = outcome;
	if (response.ok) return data as T;
	throw refusal(response.status, error);
}

/** What an answer that is not a success is thrown as. */
export function refusal(status: number, body: unknown): ApiError {
	const failure = new ApiError(status, typeof body === 'object' && body !== null ? body : {});
	if (failure.code === 'session.ended') onSessionEnded();
	return failure;
}

/** A key for a request that creates something, so that asking again after
 *  a lost answer does not create it twice. */
export function idempotencyKey(): string {
	return crypto.randomUUID();
}
