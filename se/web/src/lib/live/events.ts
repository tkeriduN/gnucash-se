// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * What the server tells those who listen (GET …/events), read and sorted
 * out: what has changed and by whom, and who is here. Nothing here knows
 * of a connection. Design: docs/design/21-real-time.md.
 */

/** A command changed these resources. */
export type Change = {
	resources: string[];
	/** The user whose command it was. */
	by: string;
	/** The window that it came from, if that was said. */
	client: string;
};

/** A window that has the company open. */
export type Present = {
	client: string;
	user: string;
	/** What the user is called, when the server knows. */
	name: string;
	/** What the window shows, as "vouchers/ID"; "" for nothing in particular. */
	resource: string;
	editing: boolean;
};

const text = (value: unknown) => (typeof value === 'string' ? value : '');

function parsed(data: string): Record<string, unknown> | null {
	try {
		const value: unknown = JSON.parse(data);
		return typeof value === 'object' && value !== null && !Array.isArray(value)
			? (value as Record<string, unknown>)
			: null;
	} catch {
		return null;
	}
}

/** The data of a `change` event; nothing if it is not one. */
export function parseChange(data: string): Change | null {
	const value = parsed(data);
	if (!value || !Array.isArray(value.resources)) return null;
	return {
		resources: value.resources.filter((one): one is string => typeof one === 'string'),
		by: text(value.by),
		client: text(value.client)
	};
}

/** The data of a `presence` event: everyone who is here; nothing if it is
 *  not one. */
export function parsePresence(data: string): Present[] | null {
	const value = parsed(data);
	if (!value || !Array.isArray(value.present)) return null;
	return value.present.flatMap((one: unknown) => {
		if (typeof one !== 'object' || one === null) return [];
		const window = one as Record<string, unknown>;
		const client = text(window.client);
		const user = text(window.user);
		if (!client || !user) return [];
		return [
			{
				client,
				user,
				name: text(window.name),
				resource: text(window.resource),
				editing: window.editing === true
			}
		];
	});
}

/** A name for this window: what its requests are told with, so that it can
 *  tell its own changes from those of others. It is no secret. */
export function makeWindowName(random: (bytes: Uint8Array<ArrayBuffer>) => void): string {
	const letters = 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_';
	const bytes = new Uint8Array(16);
	random(bytes);
	return Array.from(bytes, (byte) => letters[byte % 64]).join('');
}

/**
 * Whether the change is this window's own. The name of a window is one
 * that anybody can send, so the user has to be the window's own as well:
 * somebody else's command is somebody else's change, whatever it says.
 */
export function isOwn(change: Change, user: string, client: string): boolean {
	return change.client !== '' && change.client === client && change.by === user;
}

/** Whether a change that names @a changed concerns one who shows @a shown.
 *  The names are held against each other as they are: the server names the
 *  list ("vouchers") as well as the one in it ("vouchers/ID"). */
export function concerns(shown: readonly string[], changed: ReadonlySet<string>): boolean {
	return shown.some((one) => changed.has(one));
}

/** One person who is here, with every window that they have open. */
export type Person = {
	user: string;
	/** What to call them: their name, or the user name when none is known. */
	name: string;
	windows: Present[];
};

/**
 * The others who are here: everyone but this window's own user, one for
 * each user, by name. One's own other windows are not somebody else.
 */
export function others(present: readonly Present[], user: string): Person[] {
	const people = new Map<string, Person>();
	for (const one of present) {
		if (one.user === user) continue;
		const person = people.get(one.user) ?? {
			user: one.user,
			name: one.name || one.user,
			windows: []
		};
		person.windows.push(one);
		people.set(one.user, person);
	}
	return [...people.values()].sort((a, b) => a.name.localeCompare(b.name, 'sv'));
}

/** Who else shows a resource, and how. */
export type Company = {
	/** Other people who have it open, by name; those who are changing it first. */
	people: { user: string; name: string; editing: boolean }[];
	/** This user has it open in another window too, and is changing it there. */
	ownOtherWindow: boolean;
	ownOtherEditing: boolean;
};

/** Those who have @a resource open, apart from this window. */
export function at(
	present: readonly Present[],
	resource: string,
	user: string,
	client: string
): Company {
	const people = new Map<string, { user: string; name: string; editing: boolean }>();
	let ownOtherWindow = false;
	let ownOtherEditing = false;
	if (resource !== '')
		for (const one of present) {
			if (one.resource !== resource) continue;
			if (one.user === user) {
				if (one.client === client) continue;
				ownOtherWindow = true;
				ownOtherEditing ||= one.editing;
				continue;
			}
			const person = people.get(one.user) ?? {
				user: one.user,
				name: one.name || one.user,
				editing: false
			};
			person.editing ||= one.editing;
			people.set(one.user, person);
		}
	return {
		people: [...people.values()].sort(
			(a, b) => Number(b.editing) - Number(a.editing) || a.name.localeCompare(b.name, 'sv')
		),
		ownOtherWindow,
		ownOtherEditing
	};
}

/** Two letters for a person, for a mark the size of a letter or two. */
export function initials(name: string): string {
	const words = name.trim().split(/\s+/u).filter(Boolean);
	if (words.length === 0) return '?';
	const first = [...words[0]][0] ?? '';
	const last = words.length > 1 ? ([...words[words.length - 1]][0] ?? '') : '';
	return (first + last).toLocaleUpperCase('sv');
}

/**
 * The readings that changes lead to, collected: what comes within a moment
 * is one reading, and a reading that is under way is not begun twice, but
 * done once more when it is finished if something came meanwhile.
 */
export class Readings {
	#subscribers = new Set<Subscriber>();
	/* What has changed and is not yet read: for each resource, who changed
	 * it, apart for this window's own changes and for those of others. */
	#others = new Map<string, Set<string>>();
	#own = new Map<string, Set<string>>();
	#everything = false;
	#timer: ReturnType<typeof setTimeout> | undefined;
	readonly #delay: number;

	constructor(delay = 150) {
		this.#delay = delay;
	}

	/**
	 * Have @a read called when one of @a shown has changed, with the users
	 * whose changes they were (nobody, when everything is read again because
	 * what happened is not known). With @a own, also when the change was this
	 * window's own. The answer ends it.
	 */
	subscribe(shown: readonly string[], read: Read, own = false): () => void {
		const subscriber: Subscriber = { shown, read, own, busy: false, again: null };
		this.#subscribers.add(subscriber);
		return () => this.#subscribers.delete(subscriber);
	}

	/** A change has come: @a by changed @a resources. */
	changed(resources: readonly string[], own: boolean, by = '') {
		const kept = own ? this.#own : this.#others;
		for (const one of resources) {
			const who = kept.get(one) ?? new Set<string>();
			if (by) who.add(by);
			kept.set(one, who);
		}
		this.#soon();
	}

	/** What happened meanwhile is not known: everything is read again. */
	reset() {
		this.#everything = true;
		this.#soon();
	}

	/** Nothing more is read. */
	stop() {
		clearTimeout(this.#timer);
		this.#timer = undefined;
		this.#others.clear();
		this.#own.clear();
		this.#everything = false;
	}

	#soon() {
		this.#timer ??= setTimeout(() => {
			this.#timer = undefined;
			this.#flush();
		}, this.#delay);
	}

	#flush() {
		const others = this.#others;
		const own = this.#own;
		const everything = this.#everything;
		this.#others = new Map();
		this.#own = new Map();
		this.#everything = false;
		for (const subscriber of [...this.#subscribers]) {
			const who = new Set<string>();
			let concerned = everything;
			for (const one of subscriber.shown)
				for (const kept of subscriber.own ? [others, own] : [others]) {
					const by = kept.get(one);
					if (!by) continue;
					concerned = true;
					for (const user of by) who.add(user);
				}
			if (concerned) this.#read(subscriber, [...who].sort());
		}
	}

	#read(subscriber: Subscriber, who: string[]) {
		if (subscriber.busy) {
			subscriber.again = [...new Set([...(subscriber.again ?? []), ...who])].sort();
			return;
		}
		subscriber.busy = true;
		const done = () => {
			subscriber.busy = false;
			const again = subscriber.again;
			subscriber.again = null;
			if (again && this.#subscribers.has(subscriber)) this.#read(subscriber, again);
		};
		let reading: unknown;
		try {
			reading = subscriber.read(who);
		} catch {
			// The one who reads says what went wrong, where it shows.
		}
		if (reading instanceof Promise) void reading.then(done, done);
		else done();
	}
}

/** Reads again what a subscriber shows; @a by are the users who changed it. */
export type Read = (by: string[]) => unknown;

type Subscriber = {
	shown: readonly string[];
	read: Read;
	own: boolean;
	busy: boolean;
	again: string[] | null;
};
