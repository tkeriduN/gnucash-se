// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describeFailure } from '#lib/api/errors.js';
import { fetchPdf } from './pdf';

/**
 * Opens a PDF that the server makes in a tab of its own. It takes a
 * moment, and after a wait the browser may no longer take the click as
 * the user's own and keep the tab from opening: then `blocked` is the
 * address for a link.
 */
export class PdfOpener {
	making = $state(false);
	failure = $state('');
	blocked = $state('');
	#made: string[] = [];

	async open(url: string): Promise<void> {
		if (this.making) return;
		this.making = true;
		this.failure = '';
		this.blocked = '';
		try {
			const file = URL.createObjectURL(await fetchPdf(url));
			this.#made.push(file);
			if (!window.open(file, '_blank')) this.blocked = file;
		} catch (error) {
			this.failure = describeFailure(error).message;
		} finally {
			this.making = false;
		}
	}

	/** Gives back what the files took; for when the view goes. */
	dispose(): void {
		for (const url of this.#made) URL.revokeObjectURL(url);
		this.#made = [];
	}
}
