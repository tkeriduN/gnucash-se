<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The invoices from suppliers, the latest first. What is selected is kept in
the address, as for those to customers.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import BillState from '#lib/components/app/bill-state.svelte';
	import ExistingInvoiceDialog from '#lib/components/app/existing-invoice-dialog.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import RegisterCombobox from '#lib/components/app/register-combobox.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { listParties, partyChoice, readParty, type Choice } from '#lib/invoices/registers.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	type Row = Schemas['SupplierInvoiceRow'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const s = $derived(t.supplierInvoices);
	const own = $derived(company.info?.currency ?? '');
	const selections = ['all', 'open', 'overdue'] as const;
	type Selection = (typeof selections)[number];

	/* What the address says; the fields write there. */
	const text = $derived(page.url.searchParams.get('text') ?? '');
	const supplier = $derived(page.url.searchParams.get('supplier') ?? '');
	const selection = $derived.by((): Selection => {
		const asked = page.url.searchParams.get('show');
		return selections.find((one) => one === asked) ?? 'all';
	});

	let typing = $derived(text);
	let chosen = $state<Choice | null>(null);
	let chosenId = $state('');
	$effect(() => {
		chosenId = supplier;
		if (!supplier || untrack(() => chosen?.id) === supplier) return;
		void readParty(params.company, 'supplier', supplier).then(
			(party) => (chosen = partyChoice(party)),
			() => {}
		);
	});

	function go(next: { text?: string; supplier?: string; show?: string }) {
		// eslint-disable-next-line svelte/prefer-svelte-reactivity -- only written out below
		const query = new URLSearchParams();
		const all = { text, supplier, show: selection, ...next };
		if (all.text) query.set('text', all.text);
		if (all.supplier) query.set('supplier', all.supplier);
		if (all.show !== 'all') query.set('show', all.show);
		const written = query.toString();
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(page.url.pathname + (written ? `?${written}` : ''), { replace: true, reset: false });
	}

	let rows = $state<Row[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let loading = $state(false);
	let failure = $state('');
	let asked = 0;

	async function load(more: boolean) {
		paged.reading(more);
		if (more && loading) return;
		const mine = ++asked;
		loading = true;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/supplier-invoices', {
					params: {
						path: { company: params.company },
						query: {
							limit: 50,
							...(text ? { text } : {}),
							...(supplier ? { supplier } : {}),
							...(selection === 'open' ? { open: true } : {}),
							...(selection === 'overdue' ? { overdue: true } : {}),
							...(more && next ? { after: next } : {})
						}
					}
				})
			);
			if (mine !== asked) return;
			rows = more ? [...rows, ...read.items] : read.items;
			next = read.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
		loaded = true;
		loading = false;
	}

	$effect(() => {
		void [text, supplier, selection, params.company];
		untrack(() => void load(false));
	});

	const href = (id: string) =>
		resolve('/c/[company]/supplier-invoices/[invoice]', { company: params.company, invoice: id });
	const show = (amount: string, currency: string, minus: boolean) =>
		(minus && amount !== '0.00' ? '−' : '') +
		formatApi(amount, { language: i18n.language }) +
		(currency !== own ? `\u00a0${currency}` : '');

	let existing = $state<{ openWith: () => void }>();

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['supplier-invoices'],
		() => load(false)
	);
</script>

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="mr-auto text-xl font-semibold">{s.title}</h1>
		{#if company.can('invoices.issue')}
			<Button variant="outline" onclick={() => existing?.openWith()}>{v.existing.add}</Button>
		{/if}
		{#if company.can('invoices.write')}
			<Button href={href('new')}>
				<PlusIcon aria-hidden="true" />
				{s.newTitle}
			</Button>
		{/if}
	</div>

	<search class="flex flex-wrap items-end gap-3">
		<form
			class="flex flex-col gap-1.5"
			onsubmit={(event) => {
				event.preventDefault();
				go({ text: typing.trim() });
			}}
		>
			<Label for="bills-search">{t.parties.search}</Label>
			<Input
				id="bills-search"
				type="search"
				class="w-64"
				autocomplete="off"
				spellcheck="false"
				placeholder={s.searchPlaceholder}
				bind:value={typing}
				onchange={() => go({ text: typing.trim() })}
			/>
		</form>
		<div class="flex flex-col gap-1.5">
			<Label for="bills-show">{v.list.show}</Label>
			<NativeSelect
				id="bills-show"
				class="w-44"
				value={selection}
				onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
					go({ show: event.currentTarget.value })}
			>
				{#each selections as one (one)}
					<option value={one}>{v.list.selections[one]}</option>
				{/each}
			</NativeSelect>
		</div>
		<div class="flex w-64 flex-col gap-1.5">
			<Label id="bills-supplier-label" for="bills-supplier">{s.supplier}</Label>
			<RegisterCombobox
				id="bills-supplier"
				labelledby="bills-supplier-label"
				placeholder={s.allSuppliers}
				emptyText={t.parties.noMatch}
				{chosen}
				bind:value={chosenId}
				search={async (wanted: string) =>
					(
						await listParties(params.company, 'supplier', { text: wanted, hidden: true, limit: 30 })
					).items.map(partyChoice)}
				onchosen={(choice: Choice | null) => {
					chosen = choice;
					if ((choice?.id ?? '') !== supplier) go({ supplier: choice?.id ?? '' });
				}}
			/>
		</div>
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? t.parties.shown(rows.length) : ''}
		</p>
	</search>

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if rows.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">
			{text || supplier || selection !== 'all' ? t.parties.noMatch : s.empty}
		</p>
	{:else if rows.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="bills-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="bills-caption" class="sr-only">{s.caption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="amount w-16">{s.serialShort}</Table.Head>
						<Table.Head scope="col">{s.supplier}</Table.Head>
						<Table.Head scope="col" class="w-36">{v.number}</Table.Head>
						<Table.Head scope="col" class="w-28">{v.date}</Table.Head>
						<Table.Head scope="col" class="w-28">{v.due}</Table.Head>
						<Table.Head scope="col" class="w-32">{v.list.state}</Table.Head>
						<Table.Head scope="col" class="amount w-32">{v.total}</Table.Head>
						<Table.Head scope="col" class="amount w-32">{v.list.open}</Table.Head>
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each rows as row (row.id)}
						<Table.Row>
							<Table.Cell class="amount">{row.serial}</Table.Cell>
							<Table.Cell>{row.name ?? '–'}</Table.Cell>
							<Table.Cell class="font-mono">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in href -->
								<a
									class="underline-offset-4 hover:text-primary hover:underline"
									href={href(row.id)}
									aria-label={`${row.number} ${row.name ?? ''}`.trim()}
								>
									{row.number}
								</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
							</Table.Cell>
							<Table.Cell class="font-mono">{row.date}</Table.Cell>
							<Table.Cell class="font-mono">{row.due ?? ''}</Table.Cell>
							<Table.Cell><BillState {row} /></Table.Cell>
							<Table.Cell class="amount">{show(row.total, row.currency, row.credit)}</Table.Cell>
							<Table.Cell class="amount">{show(row.open, row.currency, row.credit)}</Table.Cell>
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
		{#if next}
			<div>
				<Button variant="outline" disabled={loading} onclick={() => load(true)}>
					{t.parties.fetchMore}
				</Button>
			</div>
		{/if}
	{/if}
</div>

{#if company.info}
	<ExistingInvoiceDialog
		bind:this={existing}
		companyId={params.company}
		kind="supplier"
		currency={own}
		onsaved={() => load(false)}
	/>
{/if}
