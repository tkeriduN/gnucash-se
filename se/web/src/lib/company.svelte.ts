// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, ApiError, unwrap, type Schemas } from './api/client';

/**
 * The company whose books are open, what the user may do in it, and the
 * server it is on. A book host that has just started answers at once but
 * may still be reading the books: then this waits, and says so.
 */
type Access = Schemas['CompanyAccess'];

export type CompanyState = 'idle' | 'loading' | 'ready' | 'reload-required' | 'missing' | 'failed';

class Company {
	state = $state<CompanyState>('idle');
	info = $state<Schemas['Company'] | null>(null);
	/** The open company as the user reaches it: their role there and what
	 *  it lets them do. Behind the gateway it differs between companies. */
	access = $state<Access | null>(null);
	/** Every company that the user reaches, the open one among them: to
	 *  go from one to another. */
	reachable = $state<Access[]>([]);
	server = $state<Schemas['ServerInfo'] | null>(null);
	error = $state<ApiError | null>(null);
	#timer: ReturnType<typeof setTimeout> | undefined;

	/** Whether the user may do what the permission names in the open
	 *  company. For showing the right things; the server decides for
	 *  itself with every request. */
	can(permission: string): boolean {
		return this.access?.permissions.includes(permission) ?? false;
	}

	/** The companies that the user can reach; on a book host, the one. */
	async list(): Promise<Access[]> {
		return (await unwrap(api.GET('/companies'))).items;
	}

	/** Open the company with this id; waits while the server loads it. */
	async open(id: string) {
		clearTimeout(this.#timer);
		if (this.info?.id !== id) {
			this.info = null;
			this.access = null;
		}
		try {
			// The company itself, and what the user may do in it: the second
			// is said by the list of the companies that they can reach.
			const [info, companies] = await Promise.all([
				unwrap(api.GET('/companies/{company}', { params: { path: { company: id } } })),
				this.list()
			]);
			this.access = companies.find((one) => one.id === id) ?? null;
			this.reachable = companies;
			this.info = info;
			this.state = 'ready';
			this.error = null;
		} catch (error) {
			this.error = error instanceof ApiError ? error : new ApiError(0);
			if (this.error.code === 'company.loading') {
				this.state = 'loading';
				this.#timer = setTimeout(() => void this.open(id), 1000);
			} else if (this.error.code === 'company.too-many-open') {
				// The server opens it when another company has been closed:
				// asked again, less often.
				this.state = 'loading';
				this.#timer = setTimeout(() => void this.open(id), 5000);
			} else if (this.error.code === 'reload-required') this.state = 'reload-required';
			else if (this.error.status === 404) this.state = 'missing';
			else this.state = 'failed';
		}
	}

	/**
	 * Read again what the company says of itself: somebody else has changed
	 * it. Nothing is said when that fails; what is shown stays.
	 */
	async refresh() {
		const id = this.info?.id;
		if (!id || this.state !== 'ready') return;
		try {
			const info = await unwrap(
				api.GET('/companies/{company}', { params: { path: { company: id } } })
			);
			if (this.info?.id === id && this.state === 'ready' && info.etag !== this.info.etag)
				this.info = info;
		} catch {
			// The next request that fails says what is wrong.
		}
	}

	/** About the program, for the link to its source code. */
	async aboutServer() {
		if (this.server) return;
		try {
			this.server = await unwrap(api.GET('/server'));
		} catch {
			// The link is left out, then.
		}
	}

	close() {
		clearTimeout(this.#timer);
		this.state = 'idle';
	}
}

export const company = new Company();
