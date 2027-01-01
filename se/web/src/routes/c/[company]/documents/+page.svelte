<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The inbox of supporting documents: files are added in a pile, and then
taken one after another with the document on one side and the voucher, or
the invoice from a supplier, on the other. When a voucher is saved its document is put on it and the next
one is shown. All documents can be looked up here too.
-->
<script lang="ts">
	import PencilIcon from '@lucide/svelte/icons/pencil';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteSet } from 'svelte/reactivity';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import DocumentDialog from '#lib/components/app/document-dialog.svelte';
	import DocumentsPanel from '#lib/components/app/documents-panel.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import SupplierInvoiceEditor from '#lib/components/app/supplier-invoice-editor.svelte';
	import VoucherFinder from '#lib/components/app/voucher-finder.svelte';
	import VoucherWriter from '#lib/components/app/voucher-writer.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Tabs from '#lib/components/ui/tabs/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import type { Listed } from '#lib/documents/files.js';
	import { putOnVoucher, removeDocument } from '#lib/documents/link.js';
	import { sameFiles, type SameFile } from '#lib/documents/same-file.js';
	import { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import type { PageProps } from './$types';

	type Document = Schemas['Document'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.documents);
	const mayWrite = $derived(company.can('vouchers.write'));
	const pageSize = 100;

	let view = $state<'inbox' | 'all'>('inbox');
	let typing = $state('');
	let search = $state('');
	let documents = $state<Document[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let failure = $state('');
	let selected = $state('');
	let same = $state<Record<string, SameFile[]>>({});
	/** Those that go on the same voucher as the one that is shown. */
	const together = new SvelteSet<string>();
	const shown = $derived(documents.find((one) => one.id === selected));
	const others = $derived(documents.filter((one) => one.id !== selected && together.has(one.id)));

	/* Only the answer to what was asked last is shown. */
	let asked = 0;

	async function load(more = false) {
		paged.reading(more);
		const mine = ++asked;
		try {
			const page = await unwrap(
				api.GET('/companies/{company}/documents', {
					params: {
						path: { company: params.company },
						query: {
							limit: pageSize,
							// A pile is taken from the top; what is looked up is most often late.
							...(view === 'inbox' ? { inbox: true } : { order: 'desc' }),
							...(search ? { text: search } : {}),
							...(more && next ? { after: next } : {})
						}
					}
				})
			);
			if (mine !== asked) return;
			const there = new Set(more ? documents.map((one) => one.id) : []);
			documents = [...(more ? documents : []), ...page.items.filter((one) => !there.has(one.id))];
			next = page.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
			if (!more) documents = [];
		}
		loaded = true;
		if (!documents.some((one) => one.id === selected))
			selected = view === 'inbox' ? (documents[0]?.id ?? '') : '';
	}

	$effect(() => {
		void [view, search, params.company];
		untrack(() => {
			together.clear();
			void load();
		});
	});

	/* --- Adding --------------------------------------------------------- */

	const uploads = $derived.by(() => {
		const companyId = params.company;
		return new Uploads({
			company: companyId,
			limit: () => company.server?.max_document_size,
			ondone: async (document) => {
				if (companyId !== params.company) return;
				documents = view === 'inbox' ? [...documents, document] : [document, ...documents];
				if (!selected) selected = document.id;
				const places = await sameFiles(companyId, document);
				if (places.length > 0) same[document.id] = places;
			}
		});
	});

	/* --- Putting them on a voucher --------------------------------------- */

	let books = $state<Books | null>(null);
	let way = $state('register');
	/* Counts up when a voucher has got a document, so that the list of
	 * those without is read again. */
	let version = $state(0);

	$effect(() => {
		if (company.info && mayWrite && !books)
			void loadBooks(company.info).then(
				(read) => (books = read),
				(error) => (failure = describeFailure(error).message)
			);
	});

	let invoicing = $state.raw<Invoicing | null>(null);
	const mayInvoice = $derived(company.can('invoices.write'));
	$effect(() => {
		if (company.info && mayInvoice && way === 'supplier-invoice' && !invoicing)
			void loadInvoicing(company.info).then(
				(read) => (invoicing = read),
				(error) => (failure = describeFailure(error).message)
			);
	});

	async function putOn(voucher: Schemas['Voucher'], told = false) {
		if (!shown) return;
		const companyId = params.company;
		const done: string[] = [];
		for (const document of [shown, ...others])
			if (await putOnVoucher(companyId, voucher.id, document)) {
				done.push(document.id);
				// A voucher that was just written says for itself that it is saved.
				if (told) toast.success(d.linked(document.name, voucher.voucher ?? d.unposted));
			}
		await wentOn(done);
	}

	/** These have a voucher now: on to the next of those that have none. */
	async function wentOn(done: readonly string[]) {
		const at = documents.findIndex((one) => one.id === selected);
		done.forEach((id) => together.delete(id));
		++version;
		if (view === 'inbox') {
			// The next of those that are left: the one that comes after it.
			const after = documents.slice(at).find((one) => !done.includes(one.id));
			documents = documents.filter((one) => !done.includes(one.id));
			selected = (after ?? documents[0])?.id ?? '';
			if (documents.length === 0 && next) await load();
		} else for (const id of done) await reread(id);
	}

	async function reread(id: string) {
		try {
			const now = await unwrap(
				api.GET('/companies/{company}/documents/{document}', {
					params: { path: { company: params.company, document: id } }
				})
			);
			documents = documents.map((one) => (one.id === id ? now : one));
		} catch {
			// Shown as it was until the list is read again.
		}
	}

	/* --- One document ---------------------------------------------------- */

	let dialog = $state<{ openWith: (document: Document) => void }>();

	async function remove(document: Document) {
		if (!(await removeDocument(params.company, document))) return;
		const at = documents.findIndex((one) => one.id === document.id);
		documents = documents.filter((one) => one.id !== document.id);
		together.delete(document.id);
		if (selected === document.id) selected = (documents[at] ?? documents[at - 1])?.id ?? '';
	}

	const of = (listed: Listed) => documents.find((one) => one.id === listed.id);
	const mayRemove = (document: Document) => !document.vouchers.some((one) => one.posted);

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['documents'],
		() => load()
	);
</script>

<svelte:head><title>{d.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-[110rem] flex-col gap-4">
	<h1 class="text-xl font-semibold">{d.title}</h1>
	{#if mayWrite}<p class="max-w-prose text-sm text-muted-foreground">{d.intro}</p>{/if}

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="@container">
			<div class="grid gap-6 @min-[68rem]:grid-cols-[minmax(0,2fr)_minmax(0,3fr)]">
				<DocumentsPanel
					companyId={params.company}
					{documents}
					uploads={mayWrite ? uploads : undefined}
					{same}
					bind:selected
					heading="{view === 'inbox' ? d.viewInbox : d.viewAll} ({documents.length}{next
						? '+'
						: ''})"
					empty={search || view === 'all' ? d.noMatch : d.inboxEmpty}
				>
					{#snippet filter()}
						<search class="flex flex-wrap items-end gap-3">
							<div class="flex flex-col gap-1.5">
								<Label for="documents-view">{d.view}</Label>
								<NativeSelect id="documents-view" class="w-40" bind:value={view}>
									<option value="inbox">{d.viewInbox}</option>
									<option value="all">{d.viewAll}</option>
								</NativeSelect>
							</div>
							<form
								class="flex min-w-48 flex-1 flex-col gap-1.5"
								onsubmit={(event) => {
									event.preventDefault();
									search = typing.trim();
								}}
							>
								<Label for="documents-search">{d.search}</Label>
								<Input
									id="documents-search"
									type="search"
									autocomplete="off"
									bind:value={typing}
									onchange={() => (search = typing.trim())}
								/>
							</form>
						</search>
					{/snippet}
					{#snippet actions(listed: Listed)}
						{@const document = of(listed)}
						{#if mayWrite && view === 'inbox' && selected && listed.id !== selected}
							<label class="flex items-center gap-1.5 px-2 text-xs">
								<Checkbox
									checked={together.has(listed.id)}
									onCheckedChange={(on: boolean) =>
										on ? together.add(listed.id) : together.delete(listed.id)}
									aria-label={d.include(listed.name)}
								/>
								{d.includeShort}
							</label>
						{/if}
						{#if document && mayWrite && mayRemove(document)}
							<Button
								type="button"
								variant="ghost"
								size="icon-sm"
								title={t.common.remove}
								aria-label={d.removeOne(listed.name)}
								onclick={() => remove(document)}
							>
								<Trash2Icon aria-hidden="true" />
							</Button>
						{/if}
					{/snippet}
					{#snippet about(listed: Listed)}
						{@const document = of(listed)}
						{#if document?.note}
							<p class="px-3 pb-2 text-xs break-words text-muted-foreground">{document.note}</p>
						{/if}
					{/snippet}
					{#snippet more()}
						{#if next}
							<div>
								<Button variant="outline" size="sm" onclick={() => load(true)}>
									{t.vouchers.list.more}
								</Button>
							</div>
						{/if}
					{/snippet}
				</DocumentsPanel>

				<div class="flex min-w-0 flex-col gap-4">
					{#if !shown}
						{#if documents.length > 0}
							<p class="text-sm text-muted-foreground">{d.choosePrompt}</p>
						{/if}
					{:else}
						<section class="flex flex-col gap-2" aria-labelledby="document-heading">
							<div class="flex flex-wrap items-center gap-2">
								<h2 id="document-heading" class="text-base font-semibold break-words">
									{shown.name}
								</h2>
								{#if mayWrite}
									<Button
										type="button"
										variant="ghost"
										size="icon-sm"
										title={d.edit}
										aria-label={d.edit}
										onclick={() => shown && dialog?.openWith(shown)}
									>
										<PencilIcon aria-hidden="true" />
									</Button>
								{/if}
							</div>
							<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
								<dt class="text-muted-foreground">{d.addedAt}</dt>
								<dd>{d.addedBy(localMoment(shown.added_at), shown.added_by ?? '')}</dd>
								{#if shown.note}
									<dt class="text-muted-foreground">{d.note}</dt>
									<dd class="break-words whitespace-pre-line">{shown.note}</dd>
								{/if}
								<dt class="text-muted-foreground">{d.on}</dt>
								<dd class="flex flex-col">
									{#each shown.vouchers as voucher (voucher.id)}
										<span>
											<a
												class="inline-flex min-h-6 items-center text-primary underline underline-offset-4
													{voucher.struck ? 'line-through' : ''}"
												href={resolve('/c/[company]/vouchers/[voucher]', {
													company: params.company,
													voucher: voucher.id
												})}
											>
												{[voucher.voucher, voucher.date, voucher.text].filter(Boolean).join(' ')}
											</a>
											{#if voucher.struck}
												<span class="text-destructive">{d.struck}</span>
												{voucher.reason ?? ''}
											{/if}
										</span>
									{:else}
										{d.onNone}
									{/each}
								</dd>
							</dl>
						</section>
						{#if mayWrite && books}
							{#if others.length > 0}
								<p class="text-sm" role="status">{d.together(others.length)}</p>
							{/if}
							<Tabs.Root bind:value={way}>
								<Tabs.List
									class="max-w-full flex-wrap justify-start group-data-horizontal/tabs:h-auto"
								>
									<Tabs.Trigger value="register">{d.register}</Tabs.Trigger>
									{#if mayInvoice}
										<Tabs.Trigger value="supplier-invoice">
											{t.supplierInvoices.one}
										</Tabs.Trigger>
									{/if}
									<Tabs.Trigger value="existing">{d.existing}</Tabs.Trigger>
								</Tabs.List>
								<Tabs.Content value="register" class="pt-2">
									<VoucherWriter
										companyId={params.company}
										{books}
										storageKey="gcse-draft-inbox-{params.company}"
										startInDate={false}
										onsaved={(voucher: Schemas['Voucher']) => putOn(voucher)}
									/>
								</Tabs.Content>
								<Tabs.Content value="supplier-invoice" class="pt-2">
									{#if invoicing}
										<SupplierInvoiceEditor
											companyId={params.company}
											{invoicing}
											documents={[shown, ...others].map((one) => one.id)}
											heading={t.supplierInvoices.newTitle}
											onsaved={() => wentOn([shown, ...others].map((one) => one.id))}
										/>
									{:else}
										<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
									{/if}
								</Tabs.Content>
								<Tabs.Content value="existing" class="pt-2">
									<VoucherFinder
										companyId={params.company}
										series={books.series.map((one) => one.code)}
										{version}
										onchosen={(voucher: Schemas['Voucher']) => putOn(voucher, true)}
									/>
								</Tabs.Content>
							</Tabs.Root>
						{/if}
					{/if}
				</div>
			</div>
		</div>
	{/if}
</div>

<DocumentDialog
	bind:this={dialog}
	companyId={params.company}
	onsaved={(changed: Document) => {
		documents = documents.map((one) => (one.id === changed.id ? changed : one));
		toast.success(d.changed);
	}}
/>
