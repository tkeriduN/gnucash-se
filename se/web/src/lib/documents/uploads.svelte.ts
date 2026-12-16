// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { SvelteSet } from 'svelte/reactivity';
import { idempotencyKey, type Schemas } from '#lib/api/client.js';
import { describeFailure } from '#lib/api/errors.js';
import { i18n } from '#lib/i18n/index.svelte.js';
import { formatSize } from './files';
import { sendFile, type Sending } from './send';

type Document = Schemas['Document'];

export type UploadState = 'waiting' | 'sending' | 'failed' | 'done' | 'removed';

/** One file that is to be a document. */
export class Upload {
	readonly key = idempotencyKey();
	readonly file: File;
	state = $state<UploadState>('waiting');
	/** How much has been sent, from 0 to 1. */
	sent = $state(0);
	/** What went wrong, in words. */
	failure = $state('');
	/** Whether another try can help: not for a file that is too large. */
	again = $state(true);
	/** The document; null if the file was given up. */
	readonly finished: Promise<Document | null>;
	settle: (document: Document | null) => void = () => {};
	sending: Sending | undefined;

	constructor(file: File) {
		this.file = file;
		this.finished = new Promise((settle) => (this.settle = settle));
	}
}

/**
 * The files that are being sent, one after another in the order they were
 * added. They go on being sent when the page that they were added on is
 * left for another page of the client.
 */
export class Uploads {
	/** Those that are not documents yet. */
	readonly under = new SvelteSet<Upload>();
	readonly #company: string;
	readonly #voucher: string | undefined;
	readonly #limit: () => number | undefined;
	readonly #ondone: (document: Document, upload: Upload) => void | Promise<void>;
	#running = false;

	constructor(options: {
		company: string;
		/** The voucher that they are put on; otherwise they go to the inbox. */
		voucher?: string;
		/** The most that a file may be, in bytes, if it is known. */
		limit: () => number | undefined;
		/** Sees to its own failures: the file is there. */
		ondone: (document: Document, upload: Upload) => void | Promise<void>;
	}) {
		this.#company = options.company;
		this.#voucher = options.voucher;
		this.#limit = options.limit;
		this.#ondone = options.ondone;
	}

	/** Whether something is being sent, or waits for it. */
	get busy(): boolean {
		return [...this.under].some((one) => one.state === 'waiting' || one.state === 'sending');
	}

	add(files: Iterable<File>): Upload[] {
		const added = [...files].map((file) => new Upload(file));
		for (const upload of added) {
			const limit = this.#limit();
			const refused =
				upload.file.size === 0
					? i18n.t.documents.emptyFile
					: limit !== undefined && upload.file.size > limit
						? i18n.t.documents.tooLarge(formatSize(limit, i18n.language))
						: '';
			if (refused) {
				upload.state = 'failed';
				upload.failure = refused;
				upload.again = false;
			}
			this.under.add(upload);
		}
		void this.#run();
		return added;
	}

	retry(upload: Upload) {
		if (upload.state !== 'failed' || !upload.again) return;
		upload.state = 'waiting';
		upload.failure = '';
		upload.sent = 0;
		void this.#run();
	}

	/** Give a file up, also while it is being sent. */
	remove(upload: Upload) {
		upload.state = 'removed';
		this.under.delete(upload);
		upload.sending?.stop();
		upload.settle(null);
	}

	async #run() {
		if (this.#running) return;
		this.#running = true;
		for (;;) {
			const upload = [...this.under].find((one) => one.state === 'waiting');
			if (!upload) break;
			await this.#send(upload);
		}
		this.#running = false;
	}

	async #send(upload: Upload) {
		upload.state = 'sending';
		upload.sending = sendFile(this.#company, upload.file, {
			name: upload.file.name,
			voucher: this.#voucher,
			key: upload.key,
			onprogress: (sent) => (upload.sent = sent)
		});
		let document: Document;
		try {
			document = await upload.sending.document;
		} catch (error) {
			// remove() may have run while the file was on its way.
			if ((upload.state as UploadState) === 'removed') return;
			upload.state = 'failed';
			upload.failure = describeFailure(error).message;
			return;
		}
		upload.state = 'done';
		this.under.delete(upload);
		upload.settle(document);
		await this.#ondone(document, upload);
	}
}
