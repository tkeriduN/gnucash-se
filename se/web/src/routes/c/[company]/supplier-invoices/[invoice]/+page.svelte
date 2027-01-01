<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice from a supplier with its papers beside it. The address "new" is
one that is being entered; `document` in it names papers from the inbox.
-->
<script lang="ts">
	import UnlinkIcon from '@lucide/svelte/icons/unlink';
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ChangedElsewhere from '#lib/components/app/changed-elsewhere.svelte';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import DocumentsPanel from '#lib/components/app/documents-panel.svelte';
	import SupplierInvoiceEditor from '#lib/components/app/supplier-invoice-editor.svelte';
	import SupplierInvoiceView from '#lib/components/app/supplier-invoice-view.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import type { Listed } from '#lib/documents/files.js';
	import { sameFiles, type SameFile } from '#lib/documents/same-file.js';
	import { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import { loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import type { PageProps } from './$types';

	type Bill = Schemas['SupplierInvoice'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.supplierInvoices);

	let invoicing = $state.raw<Invoicing | null>(null);
	let series = $state<string[]>([]);
	let bill = $state.raw<Bill | null>(null);
	let papers = $state<Listed[]>([]);
	let selected = $state('');
	let same = $state<Record<string, SameFile[]>>({});
	let correcting = $state(false);
	let loaded = $state(false);
	let failure = $state('');
	/** Counted up when the form is to start anew. */
	let edition = $state(0);
	let asked = 0;

	const read = (id: string) =>
		unwrap(
			api.GET('/companies/{company}/supplier-invoices/{invoice}', {
				params: { path: { company: params.company, invoice: id } }
			})
		);
	/** The papers of a voucher that is there, those of an invoice that is not
	 *  in the books until it is paid, or those from the inbox. */
	async function readPapers(one: Bill | null): Promise<Listed[]> {
		const path = { company: params.company };
		const kept = one ? one.documents : page.url.searchParams.getAll('document');
		if (one && kept.length === 0)
			return one.voucher
				? ((
						await unwrap(
							api.GET('/companies/{company}/vouchers/{voucher}', {
								params: { path: { ...path, voucher: one.voucher } }
							})
						)
					).documents ?? [])
				: [];
		return Promise.all(
			kept.map((document) =>
				unwrap(
					api.GET('/companies/{company}/documents/{document}', {
						params: { path: { ...path, document } }
					})
				)
			)
		);
	}

	async function load(id: string) {
		const info = company.info;
		if (!info) return;
		const mine = ++asked;
		loaded = false;
		try {
			const [context, one, codes] = await Promise.all([
				invoicing ?? loadInvoicing(info),
				id === 'new' ? null : read(id),
				unwrap(
					api.GET('/companies/{company}/series', { params: { path: { company: params.company } } })
				)
			]);
			const files = await readPapers(one);
			if (mine !== asked) return;
			invoicing = context;
			series = codes.items.map((entry) => entry.code);
			bill = one;
			papers = files;
			selected = files.find((file) => !file.struck)?.id ?? '';
			same = {};
			correcting = false;
			failure = '';
			elsewhere = '';
			edition++;
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		const id = params.invoice;
		if (!company.info) return;
		untrack(() => void load(id));
	});

	/** Read again what settles it, without the page going blank. */
	async function again() {
		try {
			bill = await read(params.invoice);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* The files of one that is being entered go to the inbox first, and are
	 * put on its voucher when there is one. */
	const uploads = $derived.by(() => {
		const { company: companyId, invoice } = params;
		if (invoice !== 'new') return undefined;
		return new Uploads({
			company: companyId,
			limit: () => company.server?.max_document_size,
			ondone: async (document) => {
				if (companyId !== params.company || params.invoice !== 'new') return;
				papers.push(document);
				if (!selected) selected = document.id;
				const places = await sameFiles(companyId, document);
				if (places.length > 0) same[document.id] = places;
			}
		});
	});

	const go = (id: string) =>
		goto(
			resolve('/c/[company]/supplier-invoices/[invoice]', { company: params.company, invoice: id }),
			{ replace: true }
		);

	const editing = $derived(!bill || correcting);

	/* Somebody else saved what is being written here: who. */
	let elsewhere = $state('');

	follow(
		() => (bill ? [`supplier-invoices/${bill.id}`] : []),
		async (by) => {
			const at = bill;
			if (!at) return;
			if (!editing) return again();
			try {
				const now = await read(at.id);
				if (bill?.id === at.id && now.etag !== bill.etag) elsewhere = live.who(by);
			} catch {
				if (bill?.id === at.id) elsewhere = live.who(by);
			}
		}
	);
	const title = $derived(
		bill
			? correcting
				? s.correctTitle(bill.number)
				: bill.credit
					? t.invoices.creditNumber(bill.number)
					: t.invoices.invoiceNumber(bill.number)
			: s.newTitle
	);
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

{#if failure}
	<Alert.Root variant="destructive">
		<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
		<Alert.Description>{failure}</Alert.Description>
	</Alert.Root>
{/if}
{#if !loaded}
	<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
{:else if invoicing && !failure}
	{#if bill}
		<div class="mx-auto mb-4 flex max-w-6xl flex-col gap-2 empty:hidden">
			<PresenceNote resource={`supplier-invoices/${bill.id}`} {editing} />
			{#if elsewhere}
				<ChangedElsewhere who={elsewhere} onread={() => void load(params.invoice)} />
			{/if}
		</div>
	{/if}
	{#if !bill && !company.can('invoices.write')}
		<p class="text-sm text-muted-foreground">{i18n.error('auth.forbidden')}</p>
	{:else}
		<div class="@container mx-auto {papers.length > 0 || editing ? 'max-w-[110rem]' : 'max-w-5xl'}">
			<div
				class="grid items-start gap-6
					{papers.length > 0 || !bill ? '@min-[68rem]:grid-cols-[minmax(0,2fr)_minmax(0,3fr)]' : ''}"
			>
				{#if papers.length > 0 || !bill}
					<div class="min-w-0 @max-[68rem]:order-last">
						<DocumentsPanel
							companyId={params.company}
							documents={papers}
							{uploads}
							{same}
							bind:selected
						>
							{#snippet actions(document: Listed)}
								{#if !bill}
									<Button
										type="button"
										variant="ghost"
										size="icon-sm"
										title={t.documents.unlink}
										aria-label={t.documents.unlinkOne(document.name)}
										onclick={() => {
											papers = papers.filter((one) => one.id !== document.id);
											if (selected === document.id) selected = '';
										}}
									>
										<UnlinkIcon aria-hidden="true" />
									</Button>
								{/if}
							{/snippet}
						</DocumentsPanel>
					</div>
				{/if}
				{#if editing}
					<div class="flex min-w-0 flex-col gap-4">
						<div class="flex flex-wrap items-center gap-2">
							<h1 class="mr-auto text-xl font-semibold">{title}</h1>
							{#if bill}
								<Button type="button" variant="outline" onclick={() => (correcting = false)}>
									{t.common.cancel}
								</Button>
							{/if}
						</div>
						{#key edition}
							<SupplierInvoiceEditor
								companyId={params.company}
								{invoicing}
								start={bill}
								supplier={page.url.searchParams.get('supplier') ?? ''}
								documents={papers.map((one) => one.id)}
								heading={title}
								onsaved={(saved: Bill) => go(saved.id)}
								onreload={() => void load(params.invoice)}
							/>
						{/key}
					</div>
				{:else if bill}
					<SupplierInvoiceView
						companyId={params.company}
						{invoicing}
						{series}
						{bill}
						onchanged={again}
						oncorrect={() => {
							edition++;
							correcting = true;
						}}
					/>
				{/if}
			</div>
		</div>
	{/if}
{/if}
