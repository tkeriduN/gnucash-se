// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { MediaQuery } from 'svelte/reactivity';

/**
 * The colour scheme: the system's unless the user has chosen one. The
 * choice lives in <meta name="color-scheme">, which the styles follow
 * (src/routes/layout.css), and in localStorage, which static/theme.js
 * reads before the first paint.
 */
export type Scheme = 'system' | 'light' | 'dark';

const storageKey = 'gcse-color-scheme';

function stored(): Scheme {
	try {
		const value = localStorage.getItem(storageKey);
		if (value === 'light' || value === 'dark') return value;
	} catch {
		// No storage: the system's.
	}
	return 'system';
}

class Theme {
	#scheme = $state<Scheme>(stored());
	#systemDark = new MediaQuery('prefers-color-scheme: dark');

	constructor() {
		// The choice may be made in another tab.
		if (typeof window !== 'undefined')
			window.addEventListener('storage', (event) => {
				if (event.key === storageKey) this.#apply(stored());
			});
	}

	get scheme(): Scheme {
		return this.#scheme;
	}

	/** What is shown right now. */
	get resolved(): 'light' | 'dark' {
		if (this.#scheme !== 'system') return this.#scheme;
		return this.#systemDark.current ? 'dark' : 'light';
	}

	get system(): 'light' | 'dark' {
		return this.#systemDark.current ? 'dark' : 'light';
	}

	set(scheme: Scheme) {
		this.#apply(scheme);
		try {
			if (scheme === 'system') localStorage.removeItem(storageKey);
			else localStorage.setItem(storageKey, scheme);
		} catch {
			// It holds for this page, then.
		}
	}

	#apply(scheme: Scheme) {
		this.#scheme = scheme;
		const meta = document.querySelector<HTMLMetaElement>('meta[name="color-scheme"]');
		if (meta) meta.content = scheme === 'system' ? 'light dark' : scheme;
	}
}

export const theme = new Theme();
