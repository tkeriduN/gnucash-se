<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice: the form while it is a draft, and what it says once it is
issued. The address "new" is one that is not saved yet; when it is, the
address becomes its own and the form stays as it is.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ChangedElsewhere from '#lib/components/app/changed-elsewhere.svelte';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import InvoiceEditor from '#lib/components/app/invoice-editor.svelte';
	import InvoiceView from '#lib/components/app/invoice-view.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import { loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import type { PageProps } from './$types';

	type Invoice = Schemas['Invoice'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);

	let invoicing = $state.raw<Invoicing | null>(null);
	let series = $state<string[]>([]);
	let invoice = $state.raw<Invoice | null>(null);
	let credited = $state.raw<Invoice | undefined>(undefined);
	let loaded = $state(false);
	let failure = $state('');
	/** Counted up when the form is to start anew. */
	let edition = $state(0);
	let asked = 0;

	const read = (id: string) =>
		unwrap(
			api.GET('/companies/{company}/invoices/{invoice}', {
				params: { path: { company: params.company, invoice: id } }
			})
		);

	async function load(id: string) {
		const info = company.info;
		if (!info) return;
		const mine = ++asked;
		loaded = false;
		try {
			const [context, one] = await Promise.all([
				invoicing ?? loadInvoicing(info),
				id === 'new' ? null : read(id)
			]);
			const original = one?.state === 'draft' && one.credits ? await read(one.credits) : undefined;
			const codes = series.length
				? series
				: (
						await unwrap(
							api.GET('/companies/{company}/series', {
								params: { path: { company: params.company } }
							})
						)
					).items.map((entry) => entry.code);
			if (mine !== asked) return;
			invoicing = context;
			series = codes;
			invoice = one;
			credited = original;
			failure = '';
			elsewhere = '';
			edition++;
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	/* When the address names another one than what is shown. After the
	 * first saving it names what the form has already. */
	$effect(() => {
		const id = params.invoice;
		if (!company.info) return;
		untrack(() => {
			if (id !== 'new' && invoice?.id === id) return;
			void load(id);
		});
	});

	async function onsaved(saved: Invoice) {
		const first = invoice === null;
		invoice = saved;
		if (first)
			await goto(
				resolve('/c/[company]/invoices/[invoice]', {
					company: params.company,
					invoice: saved.id
				}),
				{ replace: true, reset: false }
			);
	}

	/** Read again what settles it, without the page going blank. */
	async function again() {
		try {
			invoice = await read(params.invoice);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* --- What others do to it meanwhile ----------------------------------- */

	const writing = $derived(
		!!invoice && invoice.state !== 'issued' && company.can('invoices.write')
	);
	/* Somebody else saved the draft that is being written here: who. */
	let elsewhere = $state('');

	follow(
		() => (invoice ? [`invoices/${invoice.id}`] : []),
		async (by) => {
			const at = invoice;
			if (!at) return;
			if (!writing) return again();
			try {
				const now = await read(at.id);
				if (invoice?.id !== at.id) return;
				// Issued by somebody else: there is nothing left to write.
				if (now.state === 'issued') {
					invoice = now;
					elsewhere = '';
				} else if (now.etag !== invoice.etag) elsewhere = live.who(by);
			} catch {
				// Removed, most likely: reading it again says so.
				if (invoice?.id === at.id) elsewhere = live.who(by);
			}
		}
	);

	const title = $derived(
		invoice?.number
			? invoice.credit
				? v.creditNumber(invoice.number)
				: v.invoiceNumber(invoice.number)
			: invoice
				? v.draftTitle
				: v.newTitle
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
	{#if invoice}
		<div class="mx-auto mb-4 flex max-w-6xl flex-col gap-2 empty:hidden">
			<PresenceNote resource={`invoices/${invoice.id}`} editing={writing} />
			{#if elsewhere}
				<ChangedElsewhere who={elsewhere} onread={() => void load(params.invoice)} />
			{/if}
		</div>
	{/if}
	{#if invoice?.state === 'issued'}
		<InvoiceView companyId={params.company} {invoicing} {series} {invoice} onchanged={again} />
	{:else if company.can('invoices.write')}
		{#key edition}
			<InvoiceEditor
				companyId={params.company}
				{invoicing}
				start={invoice}
				customer={page.url.searchParams.get('customer') ?? ''}
				{credited}
				{onsaved}
				onissued={(issued: Schemas['Invoice']) => (invoice = issued)}
				onreload={() => void load(params.invoice)}
			/>
		{/key}
	{:else}
		<p class="text-sm text-muted-foreground">{v.mayNotWrite}</p>
	{/if}
{/if}
