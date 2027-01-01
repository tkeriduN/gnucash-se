<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The general ledger ("huvudbok"): the books in systematic order. One
account at a time, with every entry of the period and the balance after
it, or all the accounts one after the other, as the bound book was.
-->
<script lang="ts">
	import ChevronLeftIcon from '@lucide/svelte/icons/chevron-left';
	import ChevronRightIcon from '@lucide/svelte/icons/chevron-right';
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import LedgerTable from '#lib/components/app/ledger-table.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import ReportControls from '#lib/components/app/report-controls.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { fiscalYearOf, postedParameter, readQuery, writeQuery } from '#lib/reports/period.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import type { PageProps } from './$types';

	type Section = Schemas['LedgerSection'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.reports);
	const fallback = $derived(fiscalYearOf(today(), company.info?.fiscal_year_start ?? '01-01'));
	const query = $derived(readQuery(page.url.searchParams, fallback));
	/* Which account, or all of them: in the address with the period. */
	const all = $derived(page.url.searchParams.get('all') === '1');
	const accountId = $derived(page.url.searchParams.get('account') ?? '');
	const more = $derived({ account: all ? '' : accountId, all: all ? '1' : '' });

	let books = $state<Books | null>(null);
	let failure = $state('');
	/* What is shown: one section for one account, many for all of them. */
	let sections = $state<Section[]>([]);
	let next = $state('');
	let loading = $state(false);
	let loaded = $state(false);

	/* The accounts that entries are made on, in the order of the chart. */
	const accounts = $derived(
		books
			? [...books.context.accounts.values()]
					.filter((account) => !account.placeholder)
					.sort(
						(x, y) =>
							x.number.localeCompare(y.number, 'sv', { numeric: true }) ||
							x.name.localeCompare(y.name, 'sv')
					)
			: []
	);
	const place = $derived(accounts.findIndex((account) => account.id === accountId));
	const lineCount = $derived(sections.reduce((count, section) => count + section.lines.length, 0));

	function go(change: { account?: string; all?: boolean }) {
		const everything = change.all ?? (change.account === undefined ? all : false);
		const address =
			page.url.pathname +
			writeQuery(query, {
				account: everything ? '' : (change.account ?? accountId),
				all: everything ? '1' : ''
			});
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(address, { replace: true, reset: false });
	}

	/* The field holds the choice until it is one; then it is in the address. */
	let chosen = $derived(accountId);
	$effect(() => {
		if (chosen !== untrack(() => accountId)) go({ account: chosen });
	});

	/* Only the answer to the latest question is shown. */
	let asked = 0;

	async function load(further: boolean) {
		paged.reading(further);
		const mine = ++asked;
		if (!all && !accountId) {
			sections = [];
			next = '';
			loaded = true;
			return;
		}
		loading = true;
		try {
			const common = {
				from: query.from,
				to: query.to,
				...postedParameter(query),
				limit: 500,
				...(further && next ? { after: next } : {})
			};
			if (all) {
				const read = await unwrap(
					api.GET('/companies/{company}/reports/general-ledger', {
						params: { path: { company: params.company }, query: common }
					})
				);
				if (mine !== asked) return;
				const merged = further ? [...sections] : [];
				for (const section of read.accounts) {
					const last = merged.at(-1);
					// An account whose lines did not fit goes on where it was.
					if (section.continued && last && last.account.id === section.account.id)
						merged[merged.length - 1] = {
							...last,
							lines: [...last.lines, ...section.lines],
							more: section.more
						};
					else merged.push(section);
				}
				sections = merged;
				next = read.next ?? '';
			} else {
				const read = await unwrap(
					api.GET('/companies/{company}/reports/ledger', {
						params: {
							path: { company: params.company },
							query: { ...common, account: accountId }
						}
					})
				);
				if (mine !== asked) return;
				const before = further ? (sections[0]?.lines ?? []) : [];
				sections = [
					{
						account: read.account,
						opening: read.opening,
						debit: read.debit,
						credit: read.credit,
						closing: read.closing,
						lines: [...before, ...read.lines],
						more: read.next !== undefined
					}
				];
				next = read.next ?? '';
			}
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		} finally {
			if (mine === asked) {
				loading = false;
				loaded = true;
			}
		}
	}

	/** Everything that is left: page after page. */
	async function loadAll() {
		for (let guard = 0; next && guard < 1000; ++guard) await load(true);
	}

	$effect(() => {
		if (company.info && !books)
			void loadBooks(company.info)
				.then((read) => (books = read))
				.catch((error: unknown) => (failure = describeFailure(error).message));
	});

	$effect(() => {
		void [query.from, query.to, query.drafts, all, accountId, params.company];
		untrack(() => void load(false));
	});

	/* Alt+PageUp and Alt+PageDown turn to the account before and after. */
	function onkeydown(event: KeyboardEvent) {
		if (!event.altKey || all || (event.key !== 'PageUp' && event.key !== 'PageDown')) return;
		const to = accounts[place + (event.key === 'PageDown' ? 1 : -1)];
		if (place < 0 || !to) return;
		event.preventDefault();
		go({ account: to.id });
	}

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['vouchers', 'accounts'],
		() => load(false)
	);
</script>

<svelte:window {onkeydown} />
<svelte:head><title>{r.ledger.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">
		{r.ledger.title}
	</h1>

	<ReportControls
		companyId={params.company}
		{query}
		{fallback}
		{more}
		output={all || accountId
			? {
					address: pdfAddress(
						all ? '/reports/general-ledger' : '/reports/ledger',
						{
							...(all ? {} : { account: accountId }),
							from: query.from,
							to: query.to,
							...postedParameter(query)
						},
						i18n.language
					),
					title: r.ledger.title
				}
			: undefined}
	>
		<div class="flex flex-col gap-1.5">
			<Label for="ledger-mode">{r.ledger.mode}</Label>
			<NativeSelect
				id="ledger-mode"
				class="w-36"
				value={all ? 'all' : 'one'}
				onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
					go({ all: event.currentTarget.value === 'all' })}
			>
				<option value="one">{r.ledger.oneAccount}</option>
				<option value="all">{r.ledger.allAccounts}</option>
			</NativeSelect>
		</div>
		{#if !all}
			<div class="flex flex-col gap-1.5">
				<span id="ledger-account-label" class="text-sm leading-none font-medium">
					{r.ledger.account}
				</span>
				<div class="flex items-center gap-1">
					<AccountCombobox
						id="ledger-account"
						class="w-28"
						{accounts}
						emptyText={t.vouchers.noAccount}
						labelledby="ledger-account-label"
						bind:value={chosen}
					/>
					<Button
						type="button"
						variant="ghost"
						size="icon-sm"
						aria-label={r.ledger.previous}
						title="Alt+PageUp"
						disabled={place <= 0}
						onclick={() => go({ account: accounts[place - 1]?.id })}
					>
						<ChevronLeftIcon aria-hidden="true" />
					</Button>
					<Button
						type="button"
						variant="ghost"
						size="icon-sm"
						aria-label={r.ledger.next}
						title="Alt+PageDown"
						disabled={place < 0 || place >= accounts.length - 1}
						onclick={() => go({ account: accounts[place + 1]?.id })}
					>
						<ChevronRightIcon aria-hidden="true" />
					</Button>
				</div>
			</div>
		{/if}
	</ReportControls>

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	<p class="text-sm text-muted-foreground" role="status">
		{#if !loaded || (loading && sections.length === 0)}
			{t.app.loading}
		{:else if !all && !accountId}
			{r.ledger.chooseAccount}
		{:else if sections.length === 0}
			{query.drafts ? r.noEntriesWithDrafts : r.noEntries}
		{:else if all}
			{r.ledger.shown(sections.length, lineCount)}
		{:else}
			{r.ledger.linesShown(lineCount)}
		{/if}
	</p>

	{#each sections as section (section.account.id)}
		<LedgerTable
			companyId={params.company}
			account={section.account}
			opening={section.opening}
			debit={section.debit}
			credit={section.credit}
			closing={section.closing}
			lines={section.lines}
			complete={!section.more}
			currency={company.info?.currency ?? ''}
		/>
	{/each}

	{#if next}
		<div class="flex gap-2">
			<Button variant="outline" disabled={loading} onclick={() => load(true)}>{r.more}</Button>
			<Button variant="ghost" disabled={loading} onclick={loadAll}>{r.all}</Button>
		</div>
	{/if}
</div>
