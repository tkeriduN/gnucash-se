// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import { Uploads } from './uploads.svelte';

/** Stands in for the browser's XMLHttpRequest: the test answers. */
class Request {
	static sent: Request[] = [];
	upload: { onprogress?: (event: object) => void } = {};
	headers: Record<string, string> = {};
	address = '';
	status = 0;
	responseText = '';
	onload = () => {};
	onerror = () => {};
	onabort = () => {};
	open(_method: string, address: string) {
		this.address = address;
	}
	setRequestHeader(name: string, value: string) {
		this.headers[name] = value;
	}
	send() {
		Request.sent.push(this);
	}
	abort() {
		this.onabort();
	}
	answer(status: number, body: object) {
		this.status = status;
		this.responseText = JSON.stringify(body);
		this.onload();
	}
}

const settled = () => new Promise((done) => setTimeout(done));
const file = (name: string, size = 10) => new File(['x'.repeat(size)], name);

describe('files that are added', () => {
	let done: string[];
	let uploads: Uploads;

	beforeEach(() => {
		Request.sent = [];
		done = [];
		vi.stubGlobal('XMLHttpRequest', Request);
		uploads = new Uploads({
			company: 'c1',
			voucher: 'v1',
			limit: () => 100,
			ondone: (document: Schemas['Document']) => void done.push(document.name)
		});
	});
	afterEach(() => vi.unstubAllGlobals());

	it('are sent one after another', async () => {
		uploads.add([file('ett å.pdf'), file('två.pdf')]);
		expect(Request.sent).toHaveLength(1);
		expect(Request.sent[0].address).toBe(
			'/api/v1/companies/c1/documents?name=ett+%C3%A5.pdf&voucher=v1'
		);
		expect(uploads.busy).toBe(true);
		Request.sent[0].upload.onprogress?.({ lengthComputable: true, loaded: 5, total: 10 });
		expect([...uploads.under][0].sent).toBe(0.5);
		Request.sent[0].answer(201, { id: 'd1', name: 'ett å.pdf' });
		await settled();
		expect(Request.sent).toHaveLength(2);
		Request.sent[1].answer(201, { id: 'd2', name: 'två.pdf' });
		await settled();
		expect(done).toEqual(['ett å.pdf', 'två.pdf']);
		expect(uploads.under.size).toBe(0);
		expect(uploads.busy).toBe(false);
	});

	it('that are too large or empty are never sent', async () => {
		const [large, empty] = uploads.add([file('stor.pdf', 101), file('tom.pdf', 0)]);
		await settled();
		expect(Request.sent).toHaveLength(0);
		expect(large.state).toBe('failed');
		expect(large.failure).toContain('100 B');
		expect(empty.failure).not.toBe('');
		// Another try would not help.
		uploads.retry(large);
		expect(large.state).toBe('failed');
	});

	it('are sent again with the same key, so that there is one document', async () => {
		const [one] = uploads.add([file('ett.pdf')]);
		Request.sent[0].onerror();
		await settled();
		expect(one.state).toBe('failed');
		expect(uploads.busy).toBe(false);
		uploads.retry(one);
		expect(Request.sent[1].headers['Idempotency-Key']).toBe(
			Request.sent[0].headers['Idempotency-Key']
		);
		Request.sent[1].answer(201, { id: 'd1', name: 'ett.pdf' });
		expect(await one.finished).toMatchObject({ id: 'd1' });
	});

	it('can be given up while they are sent, and the next one goes on', async () => {
		const [one] = uploads.add([file('ett.pdf'), file('två.pdf')]);
		uploads.remove(one);
		expect(await one.finished).toBeNull();
		await settled();
		expect(done).toEqual([]);
		expect(Request.sent[1].address).toContain('tv%C3%A5.pdf');
	});
});
