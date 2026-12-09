// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, ApiError, setCsrfToken, unwrap, whenSessionEnds, type Schemas } from './api/client';

/**
 * Who is using this browser. On a book host that runs on its own, a
 * one-time code in the address (from "gcse open") is exchanged for a
 * session; behind the gateway the same GET /session says who is logged in.
 * Design: docs/design/09-webbklient.md, section 3.2.
 */
export type SessionState =
	| 'starting'
	| 'ready'
	| 'anonymous' // Never logged in here.
	| 'ended' // Was logged in; the server no longer knows the session.
	| 'code-invalid' // The code in the address was used or too old.
	| 'unreachable'; // No answer from the server.

class Session {
	state = $state<SessionState>('starting');
	/** The name that the user signs what they do with. */
	user = $state('');
	/** The user's name as people write it. */
	displayName = $state('');
	#permissions = $state<ReadonlySet<string>>(new Set());

	constructor() {
		whenSessionEnds(() => {
			if (this.state === 'ready') this.#leave('ended');
		});
	}

	/** Whether the user may do what the permission names, of what belongs
	 *  to no company (users, new companies, the log): what they may do in
	 *  a company is said by the company (company.can). For showing the
	 *  right things; the server decides for itself with every request. */
	can(permission: string): boolean {
		return this.#permissions.has(permission);
	}

	/** Find out who is here: the session there already is, or the one
	 *  that the code in the address gives. */
	async start() {
		this.state = 'starting';
		const code = takeCodeFromAddress();
		try {
			this.#enter(await unwrap(api.GET('/session')));
			return;
		} catch (error) {
			if (!(error instanceof ApiError) || error.status !== 401) {
				this.state = 'unreachable';
				return;
			}
			if (!code) {
				this.#leave(error.code === 'session.ended' ? 'ended' : 'anonymous');
				return;
			}
		}
		try {
			this.#enter(await unwrap(api.POST('/session', { body: { code } })));
		} catch (error) {
			this.#leave(error instanceof ApiError && error.status === 0 ? 'unreachable' : 'code-invalid');
		}
	}

	async signOut() {
		try {
			await unwrap(api.DELETE('/session'));
		} catch {
			// Signed out here whatever the server says.
		}
		this.#leave('anonymous');
	}

	#enter(session: Schemas['Session']) {
		this.user = session.user;
		this.displayName = session.display_name;
		this.#permissions = new Set(session.permissions);
		setCsrfToken(session.csrf_token ?? '');
		this.state = 'ready';
	}

	#leave(state: SessionState) {
		this.user = '';
		this.displayName = '';
		this.#permissions = new Set();
		setCsrfToken('');
		this.state = state;
	}
}

/**
 * The one-time code, out of the address and out of sight. It is in the
 * fragment, which the browser sends to no server; once read it is taken
 * out of the address bar and the history too.
 */
function takeCodeFromAddress(): string {
	const match = /^#code=([0-9a-f]{16,128})$/.exec(location.hash);
	if (!match) return '';
	history.replaceState(history.state, '', location.pathname + location.search);
	return match[1];
}

export const session = new Session();
