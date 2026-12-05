// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

// Runs before the page is painted, so that it is never shown in the wrong
// theme or announced in the wrong language. Everything else about the two
// lives in src/lib/theme.svelte.ts and src/lib/i18n.
try {
	const scheme = localStorage.getItem('gcse-color-scheme');
	if (scheme === 'light' || scheme === 'dark')
		document.querySelector('meta[name="color-scheme"]').content = scheme;
	const language = localStorage.getItem('gcse-language');
	if (language === 'sv' || language === 'en') document.documentElement.lang = language;
} catch {
	// No storage: the system's theme and Swedish, as the page says.
}
