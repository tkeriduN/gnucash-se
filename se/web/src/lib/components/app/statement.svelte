<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The balance report or the result report: the accounts under the headings
of the layout that the company has chosen, with what each heading comes
to. The server lays the report out; this shows it.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount, fromApi, zero } from '#lib/money.js';
	import { fiscalYearOf, postedParameter, readQuery, writeQuery } from '#lib/reports/period.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import ReportControls from './report-controls.svelte';

	let { companyId, kind }: { companyId: string; kind: 'balance' | 'result' } = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.reports);
	const s = $derived(r.statements);
	const title = $derived(kind === 'balance' ? s.balanceTitle : s.resultTitle);
	const fallback = $derived(fiscalYearOf(today(), company.info?.fiscal_year_start ?? '01-01'));
	const query = $derived(readQuery(page.url.searchParams, fallback));
	/* Beside the period, in the address: the year before, and how much is shown. */
	const compare = $derived(page.url.searchParams.get('compare') === '1');
	const headingsOnly = $derived(page.url.searchParams.get('accounts') === '0');
	const more = $derived({ compare: compare ? '1' : '', accounts: headingsOnly ? '0' : '' });
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	let report = $state<Schemas['Report'] | null>(null);
	let failure = $state('');
	let asked = 0;

	async function load() {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET(
					kind === 'balance'
						? '/companies/{company}/reports/balance'
						: '/companies/{company}/reports/result',
					{
						params: {
							path: { company: companyId },
							query: {
								from: query.from,
								to: query.to,
								...postedParameter(query),
								...(compare ? { compare: 'previous-year' as const } : {})
							}
						}
					}
				)
			);
			if (mine !== asked) return;
			report = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void [query.from, query.to, query.drafts, compare, kind, companyId];
		untrack(() => void load());
	});

	function set(change: { compare?: boolean; headingsOnly?: boolean }) {
		const address =
			page.url.pathname +
			writeQuery(query, {
				compare: (change.compare ?? compare) ? '1' : '',
				accounts: (change.headingsOnly ?? headingsOnly) ? '0' : ''
			});
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(address, { replace: true, reset: false });
	}

	const rows = $derived(
		report ? report.rows.filter((row) => !headingsOnly || row.kind !== 'account') : []
	);
	/* A balance report that does not balance says so; it never should. */
	const difference = $derived(
		(report?.difference ?? []).map((amount) => fromApi(amount)).filter((amount) => amount !== zero)
	);
	const ledgerOf = (account: string) =>
		resolve('/c/[company]/reports/ledger', { company: companyId }) + writeQuery(query, { account });
	const indent = ['pl-2', 'pl-6', 'pl-10', 'pl-14', 'pl-16'];

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['vouchers', 'accounts'],
		() => load()
	);
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">
		{title}
	</h1>

	<ReportControls
		{companyId}
		{query}
		{fallback}
		{more}
		output={{
			address: pdfAddress(
				`/reports/${kind}`,
				{
					from: query.from,
					to: query.to,
					...postedParameter(query),
					compare: compare ? 'previous-year' : undefined,
					accounts: headingsOnly ? false : undefined
				},
				i18n.language
			),
			title
		}}
	>
		{#snippet options()}
			<label class="flex h-8 items-center gap-2 text-sm">
				<input
					type="checkbox"
					class="size-4"
					checked={compare}
					onchange={(event) => set({ compare: event.currentTarget.checked })}
				/>
				{s.compare}
			</label>
			<label class="flex h-8 items-center gap-2 text-sm">
				<input
					type="checkbox"
					class="size-4"
					checked={!headingsOnly}
					onchange={(event) => set({ headingsOnly: !event.currentTarget.checked })}
				/>
				{s.showAccounts}
			</label>
		{/snippet}
	</ReportControls>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}
	{#if difference.length > 0}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{s.unbalancedTitle}</Alert.Title>
			<Alert.Description>{s.unbalanced(show(difference[difference.length - 1]))}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !report}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if report.rows.length === 0}
		<p class="text-sm text-muted-foreground" role="status">
			{query.drafts ? r.noEntriesWithDrafts : r.noEntries}
		</p>
	{:else}
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="statement-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[40rem] text-sm">
				<caption id="statement-caption" class="sr-only">
					{s.caption(title, report.from, report.to)}
				</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-2 py-2 font-medium">{s.item}</th>
						{#each report.columns as column (column.id)}
							<th scope="col" class="amount w-36 px-2 py-2 font-medium">
								{s.columns[column.id]}
								<span class="block font-normal">
									{column.from ? `${column.from} – ${column.to}` : column.to}
								</span>
							</th>
						{/each}
					</tr>
				</thead>
				<tbody>
					{#each rows as row, index (index)}
						{@const strong = row.kind === 'heading' || row.kind === 'total'}
						<tr
							class={[
								'border-b last:border-b-0',
								row.kind === 'total' && 'bg-muted/50',
								row.kind === 'heading' && row.level === 0 && 'bg-muted/25'
							]}
							data-kind={row.kind}
						>
							<th
								scope="row"
								class={[
									'py-1 pr-2 text-left',
									indent[Math.min(row.level, indent.length - 1)],
									strong ? 'font-semibold' : 'font-normal'
								]}
							>
								{#if row.kind === 'account' && row.account}
									<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in ledgerOf -->
									<a
										class="underline-offset-2 hover:underline"
										href={ledgerOf(row.account)}
										aria-label={r.trialBalance.openLedger(
											`${row.number ?? ''} ${row.label}`.trim()
										)}
									>
										<span class="font-mono">{row.number}</span>
										{row.label}
									</a>
									<!-- eslint-enable svelte/no-navigation-without-resolve -->
								{:else}
									{row.label}
								{/if}
							</th>
							{#each row.amounts as amount, column (column)}
								<td class={['amount px-2 py-1', strong && 'font-semibold']}>
									{show(fromApi(amount))}
								</td>
							{/each}
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}
</div>
