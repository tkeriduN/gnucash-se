<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The invoices to customers: the drafts first, then the latest. What is
selected is kept in the address, so that a link can lead to what is
overdue or to the invoices of one customer.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import SettingsIcon from '@lucide/svelte/icons/settings';
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import ExistingInvoiceDialog from '#lib/components/app/existing-invoice-dialog.svelte';
	import InvoiceState from '#lib/components/app/invoice-state.svelte';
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

	type Row = Schemas['InvoiceRow'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const l = $derived(v.list);
	const mayWrite = $derived(company.can('invoices.write'));
	const own = $derived(company.info?.currency ?? '');
	const selections = ['all', 'draft', 'open', 'overdue', 'issued'] as const;
	type Selection = (typeof selections)[number];

	/* What the address says; the fields write there. */
	const text = $derived(page.url.searchParams.get('text') ?? '');
	const customer = $derived(page.url.searchParams.get('customer') ?? '');
	const selection = $derived.by((): Selection => {
		const asked = page.url.searchParams.get('show');
		return selections.find((one) => one === asked) ?? 'all';
	});

	let typing = $derived(text);
	let chosen = $state<Choice | null>(null);
	let chosenId = $state('');
	$effect(() => {
		chosenId = customer;
		if (!customer || untrack(() => chosen?.id) === customer) return;
		void readParty(params.company, 'customer', customer).then(
			(party) => (chosen = partyChoice(party)),
			() => {}
		);
	});

	function go(next: { text?: string; customer?: string; show?: string }) {
		// eslint-disable-next-line svelte/prefer-svelte-reactivity -- only written out below
		const query = new URLSearchParams();
		const all = { text, customer, show: selection, ...next };
		if (all.text) query.set('text', all.text);
		if (all.customer) query.set('customer', all.customer);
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
				api.GET('/companies/{company}/invoices', {
					params: {
						path: { company: params.company },
						query: {
							limit: 50,
							...(text ? { text } : {}),
							...(customer ? { customer } : {}),
							...(selection === 'draft' || selection === 'issued' ? { state: selection } : {}),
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
		void [text, customer, selection, params.company];
		untrack(() => void load(false));
	});

	const href = (id: string) =>
		resolve('/c/[company]/invoices/[invoice]', { company: params.company, invoice: id });
	/** The amount with its currency, when it is not that of the company. */
	const show = (amount: string | undefined, currency: string | undefined) =>
		amount === undefined
			? ''
			: formatApi(amount, { language: i18n.language }) +
				(currency && currency !== own ? `\u00a0${currency}` : '');
	const called = (row: Row) => row.number ?? (row.credit ? v.creditDraft : v.states.draft);

	let existing = $state<{ openWith: () => void }>();

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['invoices'],
		() => load(false)
	);
</script>

<svelte:head><title>{v.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="mr-auto text-xl font-semibold">{v.title}</h1>
		<Button
			variant="ghost"
			href={resolve('/c/[company]/settings/invoices', { company: params.company })}
		>
			<SettingsIcon aria-hidden="true" />
			{t.invoiceSettings.title}
		</Button>
		{#if company.can('invoices.issue')}
			<Button variant="outline" onclick={() => existing?.openWith()}>{v.existing.add}</Button>
		{/if}
		{#if mayWrite}
			<Button href={href('new')}>
				<PlusIcon aria-hidden="true" />
				{v.newTitle}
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
			<Label for="invoice-search">{t.parties.search}</Label>
			<Input
				id="invoice-search"
				type="search"
				class="w-64"
				autocomplete="off"
				spellcheck="false"
				placeholder={l.searchPlaceholder}
				bind:value={typing}
				onchange={() => go({ text: typing.trim() })}
			/>
		</form>
		<div class="flex flex-col gap-1.5">
			<Label for="invoice-show">{l.show}</Label>
			<NativeSelect
				id="invoice-show"
				class="w-44"
				value={selection}
				onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
					go({ show: event.currentTarget.value })}
			>
				{#each selections as one (one)}
					<option value={one}>{l.selections[one]}</option>
				{/each}
			</NativeSelect>
		</div>
		<div class="flex w-64 flex-col gap-1.5">
			<Label id="invoice-customer-label" for="invoice-customer">{v.customer}</Label>
			<RegisterCombobox
				id="invoice-customer"
				labelledby="invoice-customer-label"
				placeholder={l.allCustomers}
				emptyText={t.parties.noMatch}
				{chosen}
				bind:value={chosenId}
				search={async (wanted: string) =>
					(
						await listParties(params.company, 'customer', { text: wanted, hidden: true, limit: 30 })
					).items.map(partyChoice)}
				onchosen={(choice: Choice | null) => {
					chosen = choice;
					if ((choice?.id ?? '') !== customer) go({ customer: choice?.id ?? '' });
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
			{text || customer || selection !== 'all' ? t.parties.noMatch : l.empty}
		</p>
	{:else if rows.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="invoices-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="invoices-caption" class="sr-only">{l.caption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-32">{v.number}</Table.Head>
						<Table.Head scope="col">{v.customer}</Table.Head>
						<Table.Head scope="col" class="w-28">{v.date}</Table.Head>
						<Table.Head scope="col" class="w-28">{v.due}</Table.Head>
						<Table.Head scope="col" class="w-36">{l.state}</Table.Head>
						<Table.Head scope="col" class="w-32">{l.sent}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{v.total}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{l.open}</Table.Head>
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each rows as row (row.id)}
						<Table.Row>
							<Table.Cell class="font-mono">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in href -->
								<a
									class="underline-offset-4 hover:text-primary hover:underline"
									href={href(row.id)}
									aria-label={`${called(row)} ${row.name ?? ''}`.trim()}
								>
									{called(row)}
								</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
							</Table.Cell>
							<Table.Cell>{row.name ?? '–'}</Table.Cell>
							<Table.Cell class="font-mono">{row.date ?? ''}</Table.Cell>
							<Table.Cell class="font-mono">{row.due ?? ''}</Table.Cell>
							<Table.Cell><InvoiceState {row} /></Table.Cell>
							<Table.Cell>
								{#if row.reminders > 0}
									{l.reminded(row.reminded ?? '')}
								{:else if row.sent}
									<span class="font-mono">{row.sent}</span>
								{:else if row.state === 'issued' && !row.existing}
									<span class="text-muted-foreground">{l.notSent}</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="amount">
								{row.credit && row.total ? '−' : ''}{show(row.total, row.currency)}
							</Table.Cell>
							<Table.Cell class="amount">
								{row.state === 'issued'
									? (row.credit && row.open !== '0.00' ? '−' : '') + show(row.open, row.currency)
									: ''}
							</Table.Cell>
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
		currency={own}
		onsaved={() => load(false)}
	/>
{/if}
