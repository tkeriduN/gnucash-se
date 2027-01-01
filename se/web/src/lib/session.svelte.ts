// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, ApiError, setCsrfToken, unwrap, whenSessionEnds, type Schemas } from './api/client';

/**
 * Who is using this browser. On a book host that runs on its own, a
 * one-time code in the address (from "gcse open") is exchanged for a
 * session. Behind the gateway the user signs in with a name and a
 * password, which they have chosen themselves with a link that an
 * administrator handed them; the same GET /session says who is logged in.
 * A user with a second factor gives a code from their authenticator app
 * as well, and one who has none where the organisation asks for one is
 * let in only to turn one on. Where the organisation has sign-in services,
 * the browser can go to one of them and come back signed in: a whole
 * navigation to /sign-in/{id}, outside this program, that ends here again
 * with a session or with the reason in the address. Where a reverse proxy
 * in front of the server signs users in, the same GET /session begins the
 * session, and signing out is done at the proxy. On a person's own machine
 * (the gateway with profile = local) nobody signs in: the program that was
 * started opens the browser with a one-time code, as "gcse open" does.
 * Design: docs/design/09-web-client.md, section 3.2,
 * docs/design/11-gateway.md, section 10, and docs/design/22-sign-in.md.
 */
export type SessionState =
	| 'starting'
	| 'ready'
	| 'anonymous' // Never logged in here.
	| 'ended' // Was logged in; the server no longer knows the session.
	| 'code-invalid' // The code in the address was used or too old.
	| 'choose-password' // The address was a link to choose a password with.
	| 'link-invalid' // That link was used, replaced or too old.
	| 'unreachable'; // No answer from the server.

/** A sign-in service that is on: what its address here and its button say. */
export type SignInService = { id: string; name: string };

/** Why a sign-in through a service did not let the browser in, as the
 *  server says it in the address it sends the browser back to. The details
 *  are in the server's log and nowhere that the browser can read. */
export const signInErrors = [
	'unavailable',
	'denied',
	'expired',
	'invalid',
	'no-user',
	'disabled',
	'busy'
] as const;
/** Why a reverse proxy that signs users in did not get its user in here. */
export const proxyRefusals = ['proxy-no-user', 'proxy-disabled'] as const;
export type SignInError = (typeof signInErrors)[number] | (typeof proxyRefusals)[number];

/** How a browser signs in on this server: with a name and a password
 *  (the gateway), or let in by "gcse open" (a book host on its own). */
export type SignInWay = 'password' | 'code';

class Session {
	state = $state<SessionState>('starting');
	/** The name that the user signs what they do with. */
	user = $state('');
	/** The user's name as people write it. */
	displayName = $state('');
	/** How one signs in here; a book host on its own until the server has
	 *  said otherwise. */
	way = $state<SignInWay>('code');
	/** The server is the program on the user's own machine: one user, who
	 *  is asked for nothing, and a window for each company. */
	local = $state(false);
	/** The sign-in services that a browser can go through. */
	services = $state<SignInService[]>([]);
	/** A sign-in through a service just ended without a session, and why. */
	signInError = $state<SignInError | ''>('');
	/** A reverse proxy in front of the server signs users in. */
	#proxy = false;
	/** The session is one that such a proxy began. */
	#viaProxy = $state(false);
	/** Where one signs out at the proxy, if the server says. */
	#signOutUrl = $state('');
	/** A password was just chosen here: what is left is to sign in with it. */
	passwordChosen = $state(false);
	/** The organisation asks for a second factor and the user has none:
	 *  the session reaches nothing until one is on. */
	enrolmentRequired = $state(false);
	#permissions = $state<ReadonlySet<string>>(new Set());
	/** The token of the link in the address: kept here and nowhere else. */
	#link = '';

	constructor() {
		whenSessionEnds(() => {
			if (this.state !== 'ready') return;
			// Behind a proxy that signs users in, asking who one is begins
			// the session anew, for whoever the proxy says it is now.
			if (this.#proxy) void this.start();
			else this.#leave('ended');
		});
	}

	/** Whether there is anything to sign out of. A session that a proxy
	 *  began ends at the proxy: ended here alone, it would only be begun
	 *  again. */
	get canSignOut(): boolean {
		// On one's own machine there is nobody else to leave the browser to,
		// and only the program lets a browser in again.
		if (this.local) return false;
		return !this.#viaProxy || this.#signOutUrl !== '';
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
		const code = takeFromAddress(/^#code=([0-9a-f]{16,128})$/);
		const link = takeFromAddress(/^#set-password=([0-9a-f]{64})$/);
		const failed = takeFromAddress(new RegExp(`^#sign-in-error=(${signInErrors.join('|')})$`));
		if (failed) this.signInError = failed as SignInError;
		try {
			const server = await unwrap(api.GET('/server'));
			this.way = server.sign_in.includes('password') ? 'password' : 'code';
			this.local = server.profile === 'local';
			this.services = server.sign_in_services ?? [];
			this.#proxy = server.sign_in.includes('proxy');
		} catch (error) {
			if (error instanceof ApiError && error.status === 0) {
				this.state = 'unreachable';
				return;
			}
		}
		// A link to choose a password with is for whoever opens it, whoever
		// was signed in here before.
		if (link || this.#link) {
			this.#link ||= link;
			this.#leave('choose-password');
			return;
		}
		try {
			this.#enter(await unwrap(api.GET('/session')));
			return;
		} catch (error) {
			// The proxy let somebody through who is nobody here.
			if (error instanceof ApiError && error.status === 403) {
				const refusal = proxyRefusals.find((one) => error.code === `auth.${one}`);
				if (refusal) {
					this.#leave('anonymous');
					this.signInError = refusal;
					return;
				}
			}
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

	/** Sign in with a name and a password, and with a code when the user
	 *  has a second factor. Throws an ApiError if they are not let in: with
	 *  auth.second-factor-required when a code is what is missing. */
	async signIn(username: string, password: string, code?: string) {
		const body = code ? { username, password, code } : { username, password };
		this.#enter(await unwrap(api.POST('/session', { body })));
		this.passwordChosen = false;
	}

	/** Ask the server again what this session may do: after a second
	 *  factor has been turned on, it may do everything it is for. */
	async refresh() {
		this.#enter(await unwrap(api.GET('/session')));
	}

	/** Choose the password that the link in the address is for. Throws an
	 *  ApiError if the password is not taken; a link that is good no more
	 *  is a state of its own. Choosing does not sign in. */
	async choosePassword(password: string) {
		try {
			await unwrap(api.POST('/password-link', { body: { token: this.#link, password } }));
		} catch (error) {
			if (error instanceof ApiError && error.code === 'link.invalid') {
				this.#link = '';
				this.state = 'link-invalid';
				return;
			}
			throw error;
		}
		this.#link = '';
		this.passwordChosen = true;
		this.state = 'anonymous';
	}

	/** Leave the link be: on to signing in. */
	forgetLink() {
		this.#link = '';
		this.state = 'anonymous';
	}

	/** The new session that a changed password gave. */
	renew(session: Schemas['Session']) {
		this.#enter(session);
	}

	async signOut() {
		const elsewhere = this.#viaProxy ? this.#signOutUrl : '';
		try {
			await unwrap(api.DELETE('/session'));
		} catch {
			// Signed out here whatever the server says.
		}
		this.#leave('anonymous');
		// On to where the proxy signs out: the address is the server's own
		// setting, and nothing that a page or a link can choose.
		if (elsewhere && /^https?:\/\//.test(elsewhere)) location.assign(elsewhere);
	}

	#enter(session: Schemas['Session']) {
		this.user = session.user;
		this.displayName = session.display_name;
		this.#permissions = new Set(session.permissions);
		setCsrfToken(session.csrf_token ?? '');
		this.enrolmentRequired = session.enrolment_required ?? false;
		this.#viaProxy = session.via === 'proxy';
		this.#signOutUrl = session.sign_out_url ?? '';
		this.signInError = '';
		this.state = 'ready';
	}

	#leave(state: SessionState) {
		this.user = '';
		this.displayName = '';
		this.#permissions = new Set();
		setCsrfToken('');
		this.enrolmentRequired = false;
		this.#viaProxy = false;
		this.#signOutUrl = '';
		this.state = state;
	}
}

/**
 * What the address carries for this page alone (a one-time code, the token
 * of a link), out of the address and out of sight. It is in the fragment,
 * which the browser sends to no server; once read it is taken out of the
 * address bar and the history too.
 */
function takeFromAddress(pattern: RegExp): string {
	const match = pattern.exec(location.hash);
	if (!match) return '';
	history.replaceState(history.state, '', location.pathname + location.search);
	return match[1];
}

export const session = new Session();
