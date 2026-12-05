// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, ApiError, unwrap, type Schemas } from './api/client';

/**
 * The company whose books are open, and the server it is on. A book host
 * that has just started answers at once but may still be reading the
 * books: then this waits, and says so.
 */
export type CompanyState = 'idle' | 'loading' | 'ready' | 'reload-required' | 'missing' | 'failed';

class Company {
	state = $state<CompanyState>('idle');
	info = $state<Schemas['Company'] | null>(null);
	server = $state<Schemas['ServerInfo'] | null>(null);
	error = $state<ApiError | null>(null);
	#timer: ReturnType<typeof setTimeout> | undefined;

	/** The companies that the user can reach; on a book host, the one. */
	async list(): Promise<Schemas['Company'][]> {
		return (await unwrap(api.GET('/companies'))).items;
	}

	/** Open the company with this id; waits while the server loads it. */
	async open(id: string) {
		clearTimeout(this.#timer);
		if (this.info?.id !== id) this.info = null;
		try {
			this.info = await unwrap(
				api.GET('/companies/{company}', { params: { path: { company: id } } })
			);
			this.state = 'ready';
			this.error = null;
		} catch (error) {
			this.error = error instanceof ApiError ? error : new ApiError(0);
			if (this.error.code === 'company.loading') {
				this.state = 'loading';
				this.#timer = setTimeout(() => void this.open(id), 1000);
			} else if (this.error.code === 'reload-required') this.state = 'reload-required';
			else if (this.error.status === 404) this.state = 'missing';
			else this.state = 'failed';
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
