// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * On a person's own machine every company has a window (or a tab) of its
 * own, and the list of the companies has one. Windows are found again by
 * their names: opening a company that is open already goes to its window
 * as it is, and does not start it over.
 * Design: docs/design/23-local-mode-and-packages.md, section 3.
 */

/** The name of the window with the list of the companies. */
export const startWindow = 'gcse-start';

/** The name of the window that a company is opened in. */
export function windowOf(company: string): string {
	return `gcse-company-${company.replace(/[^0-9a-zA-Z-]/g, '')}`;
}

/** Whether the click is one that the browser is to deal with by itself: a
 *  middle click, or one with a key that asks for a new tab or a download. */
export function plainClick(event: {
	button: number;
	ctrlKey: boolean;
	metaKey: boolean;
	shiftKey: boolean;
	altKey: boolean;
}): boolean {
	return event.button === 0 && !event.ctrlKey && !event.metaKey && !event.shiftKey && !event.altKey;
}

/** What is needed of a window to open another: the browser's own, or one
 *  that a test stands in for it with. */
type Opener = {
	open(url: string, name: string): { location: { href: string }; focus(): void } | null;
};

/**
 * Go to the window of the company; open it at the address if there is none.
 * A window that is there is left where it is: what is half written in it
 * stays. True if it was seen to; false if the browser would not (a pop-up
 * that was blocked), and then the link is left to work as a link.
 */
export function showWindow(opener: Opener, company: string, address: string): boolean {
	let found: ReturnType<Opener['open']>;
	try {
		// With no address, a window of that name is given as it is, and a
		// new one is an empty page.
		found = opener.open('', windowOf(company));
	} catch {
		return false;
	}
	if (!found) return false;
	let empty: boolean;
	try {
		empty = found.location.href === 'about:blank';
	} catch {
		// Somebody took the window elsewhere, and what it shows is not ours
		// to read: it is the company's window again.
		empty = true;
	}
	if (empty) found.location.href = address;
	found.focus();
	return true;
}

/** For the click on a link to a company. */
export function openApart(event: MouseEvent, company: string) {
	if (!plainClick(event)) return;
	const link = event.currentTarget;
	if (!(link instanceof HTMLAnchorElement)) return;
	if (showWindow(window, company, link.href)) event.preventDefault();
}
