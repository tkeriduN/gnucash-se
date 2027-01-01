<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The trial balance ("saldobalans"): for each account what it opened the
period with, the period's debits and credits, and what it closes with.
An account leads to its page of the ledger for the same period.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ReportControls from '#lib/components/app/report-controls.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount, fromApi, sum } from '#lib/money.js';
	import { fiscalYearOf, postedParameter, readQuery, writeQuery } from '#lib/reports/period.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.reports);
	const b = $derived(r.trialBalance);
	const fallback = $derived(fiscalYearOf(today(), company.info?.fiscal_year_start ?? '01-01'));
	const query = $derived(readQuery(page.url.searchParams, fallback));
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	let balance = $state<Schemas['TrialBalance'] | null>(null);
	let failure = $state('');
	let asked = 0;

	async function load() {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/reports/trial-balance', {
					params: {
						path: { company: params.company },
						query: { from: query.from, to: query.to, ...postedParameter(query) }
					}
				})
			);
			if (mine !== asked) return;
			balance = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void [query.from, query.to, query.drafts, params.company];
		untrack(() => void load());
	});

	const opening = $derived(balance ? sum(balance.rows.map((row) => fromApi(row.opening))) : 0n);
	const closing = $derived(balance ? sum(balance.rows.map((row) => fromApi(row.closing))) : 0n);
	const ledgerOf = (account: string) =>
		resolve('/c/[company]/reports/ledger', { company: params.company }) +
		writeQuery(query, { account });

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['vouchers', 'accounts'],
		() => load()
	);
</script>

<svelte:head><title>{b.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">
		{b.title}
	</h1>

	<ReportControls
		companyId={params.company}
		{query}
		{fallback}
		output={{
			address: pdfAddress(
				'/reports/trial-balance',
				{ from: query.from, to: query.to, ...postedParameter(query) },
				i18n.language
			),
			title: b.title
		}}
	/>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !balance}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if balance.rows.length === 0}
		<p class="text-sm text-muted-foreground" role="status">
			{query.drafts ? r.noEntriesWithDrafts : r.noEntries}
		</p>
	{:else}
		<p class="text-sm text-muted-foreground" role="status">
			{b.count(balance.rows.length)}
		</p>
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="trial-balance-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[44rem] text-sm">
				<caption id="trial-balance-caption" class="sr-only">
					{b.caption(balance.from, balance.to)}
				</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="w-20 px-2 py-2 font-medium">{t.common.account}</th>
						<th scope="col" class="px-2 py-2 font-medium">{t.common.name}</th>
						<th scope="col" class="amount w-32 px-2 py-2 font-medium">{b.openingColumn}</th>
						<th scope="col" class="amount w-32 px-2 py-2 font-medium">{t.common.debit}</th>
						<th scope="col" class="amount w-32 px-2 py-2 font-medium">{t.common.credit}</th>
						<th scope="col" class="amount w-32 px-2 py-2 font-medium">{b.closingColumn}</th>
					</tr>
				</thead>
				<tbody>
					{#each balance.rows as row (row.account)}
						<tr class="border-b">
							<td class="px-2 py-1 font-mono">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in ledgerOf -->
								<a
									class="underline-offset-2 hover:underline"
									href={ledgerOf(row.account)}
									aria-label={b.openLedger(`${row.number} ${row.name}`)}
								>
									{row.number || '–'}
								</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
							</td>
							<td class="px-2 py-1">{row.name}</td>
							<td class="amount px-2 py-1">{show(fromApi(row.opening))}</td>
							<td class="amount px-2 py-1">{show(fromApi(row.debit))}</td>
							<td class="amount px-2 py-1">{show(fromApi(row.credit))}</td>
							<td class="amount px-2 py-1">{show(fromApi(row.closing))}</td>
						</tr>
					{/each}
				</tbody>
				<tfoot class="bg-muted/50 font-medium">
					<tr>
						<th scope="row" colspan="2" class="px-2 py-2 text-left font-medium">{b.sum}</th>
						<td class="amount px-2 py-2" data-testid="sum-opening">{show(opening)}</td>
						<td class="amount px-2 py-2" data-testid="sum-debit">{show(fromApi(balance.debit))}</td>
						<td class="amount px-2 py-2" data-testid="sum-credit">
							{show(fromApi(balance.credit))}
						</td>
						<td class="amount px-2 py-2" data-testid="sum-closing">{show(closing)}</td>
					</tr>
				</tfoot>
			</table>
		</div>
	{/if}
</div>
