// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { untrack } from 'svelte';
import { api, setWindowName } from '#lib/api/client.js';
import { i18n } from '#lib/i18n/index.svelte.js';
import { session } from '#lib/session.svelte.js';
import {
	at,
	isOwn,
	makeWindowName,
	others,
	parseChange,
	parsePresence,
	Readings,
	type Company,
	type Person,
	type Present,
	type Read
} from './events';

/**
 * The stream of events of the company that is open: the one connection
 * that tells this window what others change and who else is here. Pages
 * say what they show (follow()) and where the window is (here()).
 * Design: docs/design/21-real-time.md.
 */

/** The window's name: new every time the page is loaded, so that a tab that
 *  was duplicated is not taken for the one it came from. */
export const windowName = makeWindowName((bytes) => crypto.getRandomValues(bytes));
setWindowName(windowName);

/**
 * - off: no company is open.
 * - connecting: the first time, or after the server ended the stream.
 * - live: what others do is told as it is done.
 * - away: the connection was lost and is being made again by the browser.
 * - refused: the server would not open a stream; it is asked again later.
 */
export type LiveState = 'off' | 'connecting' | 'live' | 'away' | 'refused';

/** How long a window may be hidden before it says that it is nowhere. */
const hiddenAfter = 60_000;
/** How long to wait before asking a server that refused again; doubled each
 *  time, up to the longest. */
const firstRetry = 5_000;
const longestRetry = 120_000;

class Live {
	state = $state<LiveState>('off');
	/** Everyone who is here, this window too. */
	present = $state.raw<Present[]>([]);

	#company = '';
	#source: EventSource | undefined;
	#readings = new Readings();
	#retry: ReturnType<typeof setTimeout> | undefined;
	#retryIn = firstRetry;
	#hidden: ReturnType<typeof setTimeout> | undefined;
	#awayFromWindow = false;
	/* Where the window is, as its pages say; the one that said so last is
	 * the one that holds. */
	#places: { resource: string; editing: boolean }[] = [];
	#said = '';
	/* The next stream is one that cannot say where the last one was: what
	 * happened between them is not told, and everything is read again. */
	#missed = false;

	/** Listen to the company. */
	open(company: string) {
		if (this.#company === company && this.#source) return;
		this.close();
		this.#company = company;
		this.state = 'connecting';
		this.#retryIn = firstRetry;
		this.#connect();
		if (typeof document !== 'undefined')
			document.addEventListener('visibilitychange', this.#visibility);
	}

	/** Stop listening: the company is left. */
	close() {
		clearTimeout(this.#retry);
		clearTimeout(this.#hidden);
		this.#source?.close();
		this.#source = undefined;
		this.#company = '';
		this.#said = '';
		this.#missed = false;
		this.#awayFromWindow = false;
		this.#readings.stop();
		this.present = [];
		this.state = 'off';
		if (typeof document !== 'undefined')
			document.removeEventListener('visibilitychange', this.#visibility);
	}

	/** Have @a read called when one of @a shown has been changed by somebody
	 *  else, or in another window; with @a own, by this window too. */
	subscribe(shown: readonly string[], read: Read, own = false): () => void {
		return this.#readings.subscribe(shown, read, own);
	}

	/** What to call the user with this user name: their name, when they are
	 *  here and the server knows it. */
	nameOf(user: string): string {
		return this.present.find((one) => one.user === user && one.name)?.name ?? user;
	}

	/** Whose change it was, as it is to be said: the others by name; "you"
	 *  when it was made in another window of one's own. */
	who(by: readonly string[]): string {
		const l = i18n.t.live;
		const others = by.filter((user) => user !== session.user).map((user) => this.nameOf(user));
		return others.length > 0 ? l.and(others) : by.length > 0 ? l.you : l.somebody;
	}

	/** The window is at @a resource. The answer takes it back. */
	enter(resource: string, editing: boolean): () => void {
		const place = { resource, editing };
		this.#places.push(place);
		this.#say();
		return () => {
			this.#places = this.#places.filter((one) => one !== place);
			this.#say();
		};
	}

	/** The other people who are here. */
	get others(): Person[] {
		return others(this.present, session.user);
	}

	/** Who else has @a resource open. */
	at(resource: string): Company {
		return at(this.present, resource, session.user, windowName);
	}

	#connect() {
		if (typeof EventSource === 'undefined' || this.#company === '') return;
		const company = this.#company;
		const source = new EventSource(
			`/api/v1/companies/${encodeURIComponent(company)}/events?client=${windowName}`
		);
		this.#source = source;
		source.addEventListener('open', () => {
			if (this.#source !== source) return;
			if (this.#missed) this.#readings.reset();
			this.#missed = false;
			this.#retryIn = firstRetry;
			this.state = 'live';
			this.#said = '';
			this.#say();
		});
		source.addEventListener('change', (event) => {
			if (this.#source !== source) return;
			const change = parseChange((event as MessageEvent<string>).data);
			if (change)
				this.#readings.changed(
					change.resources,
					isOwn(change, session.user, windowName),
					change.by
				);
		});
		source.addEventListener('reset', () => {
			if (this.#source === source) this.#readings.reset();
		});
		source.addEventListener('presence', (event) => {
			if (this.#source !== source) return;
			const present = parsePresence((event as MessageEvent<string>).data);
			if (present) this.present = present;
		});
		source.addEventListener('error', () => {
			if (this.#source !== source) return;
			this.present = [];
			if (source.readyState === EventSource.CONNECTING) {
				// The browser asks again by itself, and says where it was:
				// the server sends what was missed, or says that it cannot.
				this.state = 'away';
				return;
			}
			// The server answered with something else than a stream: too
			// many listen, the company is being read, or the session is over.
			source.close();
			this.#source = undefined;
			this.#missed = true;
			this.state = 'refused';
			clearTimeout(this.#retry);
			this.#retry = setTimeout(() => this.#connect(), this.#retryIn);
			this.#retryIn = Math.min(this.#retryIn * 2, longestRetry);
		});
	}

	#visibility = () => {
		clearTimeout(this.#hidden);
		if (document.visibilityState === 'hidden')
			this.#hidden = setTimeout(() => {
				this.#awayFromWindow = true;
				this.#say();
			}, hiddenAfter);
		else if (this.#awayFromWindow) {
			this.#awayFromWindow = false;
			this.#say();
		}
	};

	/* Tell the server where the window is, if that is not what it was told
	 * last. One that fails is not tried again: the next stream says it. */
	#say() {
		if (this.state !== 'live' || this.#company === '') return;
		const place = this.#awayFromWindow ? undefined : this.#places[this.#places.length - 1];
		const body = { resource: place?.resource ?? '', editing: place?.editing ?? false };
		const saying = JSON.stringify(body);
		if (saying === this.#said) return;
		this.#said = saying;
		void api
			.PUT('/companies/{company}/presence/{client}', {
				params: { path: { company: this.#company, client: windowName } },
				body
			})
			.catch(() => undefined);
	}
}

export const live = new Live();

/**
 * For a component: read again with @a read when one of the resources that
 * @a shown names has been changed by somebody else. Called while the
 * component is set up; ends with it.
 */
export function follow(shown: () => readonly string[], read: Read, own = false) {
	$effect(() => {
		const names = shown();
		return untrack(() => live.subscribe(names, read, own));
	});
}

/**
 * For a list that is read a page at a time. While its first page is all
 * that is shown, it is read again by itself; once more of it has been asked
 * for, it says that it has changed instead, since reading it again would
 * take the reader back to the top. The list says how it reads (reading())
 * and shows the notice (list-changed.svelte).
 */
export function followPaged(shown: () => readonly string[], again: () => unknown): Paged {
	let grown = false;
	let stale = $state(false);
	follow(shown, () => {
		if (grown) stale = true;
		else return again();
	});
	return {
		get stale() {
			return stale;
		},
		reading(more: boolean) {
			if (more) grown = true;
			else {
				grown = false;
				stale = false;
			}
		},
		again
	};
}

export type Paged = {
	/** It has changed since it was read, and more than its first page is
	 *  shown. */
	readonly stale: boolean;
	/** Said by the list when it reads: more of it, or from the top. */
	reading(more: boolean): void;
	/** Read it from the top. */
	again(): unknown;
};

/**
 * For a component: the window is at the resource that @a resource names
 * ("" for none), and is changing it there if @a editing says so. Called
 * while the component is set up; ends with it.
 */
export function here(resource: () => string, editing: () => boolean = () => false) {
	$effect(() => {
		const name = resource();
		const changing = editing();
		if (name === '') return;
		return untrack(() => live.enter(name, changing));
	});
}
