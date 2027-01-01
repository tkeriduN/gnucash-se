<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

New vouchers, one after another (voucher-writer.svelte).

Supporting documents can be added before the voucher is saved. They are
sent at once and are then in the inbox; when the voucher is saved they are
put on it.
-->
<script lang="ts">
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import DocumentsPanel from '#lib/components/app/documents-panel.svelte';
	import VoucherWriter from '#lib/components/app/voucher-writer.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import type { Listed } from '#lib/documents/files.js';
	import { putOnVoucher, removeDocument } from '#lib/documents/link.js';
	import { sameFiles, type SameFile } from '#lib/documents/same-file.js';
	import { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);

	let books = $state<Books | null>(null);
	let failure = $state('');
	let reading = false;

	async function load() {
		if (!company.info || reading) return;
		reading = true;
		try {
			const loaded = await loadBooks(company.info);
			await readDocuments();
			books = loaded;
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (company.info && !books && !failure) void load();
	});

	/* What there is to choose among, when somebody else has changed it;
	 * what is written stays as it is. */
	follow(
		() => ['accounts', 'series'],
		async () => {
			if (!company.info || !books) return;
			try {
				books = await loadBooks(company.info);
			} catch {
				// What was read before is still there to choose among.
			}
		}
	);

	/* --- Supporting documents ------------------------------------------ */

	type Document = Schemas['Document'];
	const documentsKey = $derived(`gcse-draft-documents-${params.company}`);
	let attached = $state<Document[]>([]);
	let selected = $state('');
	let same = $state<Record<string, SameFile[]>>({});
	let uploads = $state.raw<Uploads>();

	function startUploads() {
		const companyId = params.company;
		const mine = new Uploads({
			company: companyId,
			limit: () => company.server?.max_document_size,
			ondone: async (document) => {
				// Of a voucher that is saved by now: seen to by putOn().
				if (uploads !== mine) return;
				attached.push(document);
				selected = document.id;
				toast.success(t.documents.added(document.name));
				const places = await sameFiles(companyId, document);
				if (places.length > 0) same[document.id] = places;
			}
		});
		uploads = mine;
	}

	/** Those that were added before the page was left, if they are still
	 *  in the inbox. */
	async function readDocuments() {
		startUploads();
		let kept: unknown;
		try {
			kept = JSON.parse(sessionStorage.getItem(documentsKey) ?? '[]');
		} catch {
			kept = [];
		}
		if (!Array.isArray(kept)) return;
		for (const id of kept) {
			try {
				const document = await unwrap(
					api.GET('/companies/{company}/documents/{document}', {
						params: { path: { company: params.company, document: String(id) } }
					})
				);
				if (document.vouchers.length === 0) attached.push(document);
			} catch {
				// No longer there.
			}
		}
		selected = attached[0]?.id ?? '';
	}

	$effect(() => {
		if (!books) return;
		try {
			sessionStorage.setItem(documentsKey, JSON.stringify(attached.map((one) => one.id)));
		} catch {
			// Not kept, then: they are in the inbox.
		}
	});

	/** Put what was added on the voucher, also what is still being sent;
	 *  that is waited for without keeping the next voucher waiting. */
	async function putOn(voucher: string) {
		const companyId = params.company;
		const link = (document: Document) => putOnVoucher(companyId, voucher, document);
		const there = attached;
		const coming = [...(uploads?.under ?? [])];
		clearDocuments();
		for (const document of there) await link(document);
		for (const upload of coming) {
			if (upload.state === 'failed') toast.error(t.documents.notLinked(upload.file.name));
			else void upload.finished.then((document) => (document ? link(document) : undefined));
		}
	}

	/** Begin without any. Those that were added are in the inbox. */
	function clearDocuments() {
		attached = [];
		selected = '';
		same = {};
		startUploads();
	}

	async function remove(document: Listed) {
		const found = attached.find((one) => one.id === document.id);
		if (!found || !(await removeDocument(params.company, found))) return;
		attached = attached.filter((one) => one.id !== found.id);
		if (selected === found.id) selected = attached[0]?.id ?? '';
	}
</script>

<svelte:head><title>{v.newTitle} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex flex-col gap-4 {selected ? 'max-w-[110rem]' : 'max-w-6xl'}">
	<h1 class="text-xl font-semibold">{v.newTitle}</h1>
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if !books}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="@container">
			<div
				class="grid gap-6 {selected ? '@min-[68rem]:grid-cols-[minmax(0,3fr)_minmax(0,2fr)]' : ''}"
			>
				<VoucherWriter
					companyId={params.company}
					{books}
					storageKey="gcse-draft-{params.company}"
					onsaved={(voucher: Schemas['Voucher']) => putOn(voucher.id)}
					oncleared={clearDocuments}
				/>
				<DocumentsPanel
					companyId={params.company}
					documents={attached}
					{uploads}
					{same}
					bind:selected
				>
					{#snippet actions(document: Listed)}
						<Button
							type="button"
							variant="ghost"
							size="icon-sm"
							title={t.common.remove}
							aria-label={t.documents.removeOne(document.name)}
							onclick={() => remove(document)}
						>
							<Trash2Icon aria-hidden="true" />
						</Button>
					{/snippet}
				</DocumentsPanel>
			</div>
		</div>
	{/if}
</div>
