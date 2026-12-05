// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { en } from './en';
import { sv, type ErrorCode, type Messages } from './sv';

export type Language = 'sv' | 'en';
export const languages: readonly Language[] = ['sv', 'en'];

const catalogues: Record<Language, Messages> = { sv, en };
const storageKey = 'gcse-language';

function stored(): Language {
	try {
		const value = localStorage.getItem(storageKey);
		if (value === 'sv' || value === 'en') return value;
	} catch {
		// No storage: Swedish, as the page says.
	}
	return 'sv';
}

class I18n {
	#language = $state<Language>(stored());

	get language(): Language {
		return this.#language;
	}

	/** The texts of the language in force. Read it where it is used, so
	 *  that what is shown follows a change of language. */
	get t(): Messages {
		return catalogues[this.#language];
	}

	set(language: Language) {
		this.#language = language;
		document.documentElement.lang = language;
		try {
			localStorage.setItem(storageKey, language);
		} catch {
			// It holds for this page, then.
		}
	}

	/** The text for one of the server's error codes; for a code this
	 *  client does not know, the general one. */
	error(code: string | undefined): string {
		const errors = this.t.errors;
		return code && code in errors ? errors[code as ErrorCode] : errors.unknown;
	}
}

export const i18n = new I18n();
export type { ErrorCode, Messages };
