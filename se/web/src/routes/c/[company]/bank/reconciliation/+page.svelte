<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The bank against the books on a day: the two balances, the difference, and
what explains it: the lines that are not in the books, the vouchers that
are not at the bank, and what was there before the first line
(docs/design/17-bank-import.md, section 5). Also as a PDF.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { describeFailure } from '#lib/api/errors.js';
	import {
		chosenAccount,
		loadBankAccounts,
		loadReconciliation,
		type BankAccount,
		type Reconciliation
	} from '#lib/bank/bank.js';
	import DateField from '#lib/components/app/date-field.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import ReportOutput from '#lib/components/app/report-output.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount, formatApi, fromApi, zero } from '#lib/money.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const b = $derived(t.bank);
	const r = $derived(b.reconciliation);
	const showApi = (amount: string) => formatApi(amount, { language: i18n.language });
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	let accounts = $state<BankAccount[]>([]);
	let wanted = $state<string | null>(untrack(() => page.url.searchParams.get('account')));
	let ready = $state(false);
	let failure = $state('');
	const account = $derived(chosenAccount(accounts, wanted));
	const offered = $derived(accounts.filter((one) => !one.hidden || one.id === account?.id));
	const accountId = $derived(account?.id ?? '');

	let typedDate = $state(untrack(() => page.url.searchParams.get('date') ?? ''));
	let date = $state(untrack(() => page.url.searchParams.get('date') ?? ''));
	let told = $state<Reconciliation | null>(null);

	$effect(() => {
		void params.company;
		untrack(
			() =>
				void loadBankAccounts(params.company).then(
					(read) => {
						accounts = read;
						ready = true;
					},
					(error) => {
						failure = describeFailure(error).message;
						ready = true;
					}
				)
		);
	});

	let asked = 0;
	async function load() {
		const id = accountId;
		if (!id) return void (told = null);
		const mine = ++asked;
		try {
			const read = await loadReconciliation(params.company, id, date);
			if (mine !== asked) return;
			told = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			told = null;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void [accountId, date];
		untrack(() => void load());
	});

	const linesHref = $derived(
		`${resolve('/c/[company]/bank', { company: params.company })}${accountId ? `?account=${accountId}` : ''}`
	);
	const nothing = (amount: string | undefined) => amount === undefined || fromApi(amount) === zero;

	/* What the difference is made up of, each with the sign it has in it. */
	const explained = $derived.by(() => {
		if (!told) return [];
		const rows: { what: string; amount: bigint; count?: string }[] = [];
		if (told.first_date && !nothing(told.opening_difference))
			rows.push({
				what: r.beforeFirst(told.first_date),
				amount: fromApi(told.opening_difference ?? '0')
			});
		if (told.book_only_count > 0)
			rows.push({
				what: r.booksOnly,
				count: r.vouchers(told.book_only_count),
				amount: fromApi(told.book_only_sum ?? '0')
			});
		if (told.bank_only_count > 0)
			rows.push({
				what: r.bankOnly,
				count: r.lines(told.bank_only_count),
				amount: -fromApi(told.bank_only_sum ?? '0')
			});
		if (!nothing(told.unread)) rows.push({ what: r.unread, amount: -fromApi(told.unread ?? '0') });
		if (!nothing(told.unexplained))
			rows.push({ what: r.unexplained, amount: fromApi(told.unexplained ?? '0') });
		return rows;
	});

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['bank-accounts', 'bank-lines', 'bank-matches', 'bank-statements', 'vouchers'],
		() => load()
	);
</script>

<svelte:head><title>{r.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-4">
	<p class="text-sm print:hidden">
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in linesHref -->
		<a class="text-primary underline underline-offset-4" href={linesHref}>← {b.title}</a>
	</p>
	<h1 class="text-xl font-semibold">{r.title}</h1>
	<p class="max-w-prose text-sm text-muted-foreground">{r.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !ready}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if !account}
		<p class="text-sm">{b.noAccounts}</p>
	{:else}
		<div class="flex flex-wrap items-start gap-x-4 gap-y-3">
			<div class="flex flex-col gap-1.5">
				<Label for="bank-account">{b.account}</Label>
				<NativeSelect
					id="bank-account"
					class="w-64 max-w-full"
					value={account.id}
					onchange={(event: Event) => (wanted = (event.currentTarget as HTMLSelectElement).value)}
				>
					{#each offered as one (one.id)}
						<option value={one.id}>{one.name}</option>
					{/each}
				</NativeSelect>
			</div>
			<DateField
				id="bank-reconciliation-date"
				class="w-48"
				label={r.date}
				help={r.dateHelp}
				bind:value={typedDate}
				onsettled={(value: string) => (date = value)}
			/>
			{#if told}
				<div class="ml-auto self-end">
					<ReportOutput
						companyId={params.company}
						address={pdfAddress(
							`/bank-accounts/${account.id}/reconciliation`,
							{ date: told.date },
							i18n.language
						)}
						title={r.title}
						period={`${told.name} ${told.date}`}
					/>
				</div>
			{/if}
		</div>

		{#if told}
			<dl
				class="grid max-w-xl grid-cols-[1fr_auto] gap-x-6 gap-y-1 text-sm"
				data-testid="bank-reconciliation"
			>
				<dt>{r.inBooks(told.date)}</dt>
				<dd class="amount">{showApi(told.book_balance)}</dd>
				{#if told.bank_balance !== undefined}
					<dt>{r.atBank(told.bank_date ?? told.date)}</dt>
					<dd class="amount">{showApi(told.bank_balance)}</dd>
					<dt class="font-medium">{r.difference}</dt>
					<dd class="amount font-medium">{showApi(told.difference ?? '0')}</dd>
				{/if}
			</dl>
			{#if told.bank_balance === undefined}
				<p class="text-sm text-muted-foreground" role="status">{r.noBank}</p>
			{:else if explained.length === 0}
				<p class="text-sm" role="status">{r.agrees}</p>
			{:else}
				<section class="flex flex-col gap-2" aria-labelledby="bank-explained">
					<h2 id="bank-explained" class="text-base font-semibold">{r.explained}</h2>
					<dl class="grid max-w-xl grid-cols-[1fr_auto] gap-x-6 gap-y-1 text-sm">
						{#each explained as row (row.what)}
							<dt>
								{row.what}
								{#if row.count}<span class="text-muted-foreground">({row.count})</span>{/if}
							</dt>
							<dd class="amount">{show(row.amount)}</dd>
						{/each}
					</dl>
				</section>
			{/if}

			{#each [{ id: 'bank-only', title: r.bankOnly, items: told.bank_only, count: told.bank_only_count, sum: told.bank_only_sum }, { id: 'book-only', title: r.booksOnly, items: told.book_only, count: told.book_only_count, sum: told.book_only_sum }] as list (list.id)}
				{#if list.items.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="{list.id}-heading">
						<h2 id="{list.id}-heading" class="text-base font-semibold">{list.title}</h2>
						<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
						<div
							class="overflow-x-auto rounded-lg border"
							role="region"
							aria-labelledby="{list.id}-heading"
							tabindex="0"
						>
							<table class="w-full min-w-[36rem] text-sm" data-testid={list.id}>
								<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
									<tr class="border-b">
										<th scope="col" class="w-28 px-2 py-2 font-medium">{b.day}</th>
										{#if list.id === 'book-only'}
											<th scope="col" class="w-20 px-2 py-2 font-medium">{r.voucher}</th>
										{/if}
										<th scope="col" class="px-2 py-2 font-medium">{b.text}</th>
										<th scope="col" class="w-36 px-2 py-2 font-medium">{b.state}</th>
										<th scope="col" class="amount w-32 px-2 py-2 font-medium">{b.amount}</th>
									</tr>
								</thead>
								<tbody>
									{#each list.items as item, at (at)}
										<tr class="border-b">
											<td class="px-2 py-1 font-mono">{item.date}</td>
											{#if list.id === 'book-only'}
												<td class="px-2 py-1 font-mono">
													{#if item.voucher}
														<a
															class="underline-offset-2 hover:underline"
															href={resolve('/c/[company]/vouchers/[voucher]', {
																company: params.company,
																voucher: item.voucher
															})}
														>
															{item.voucher_label ?? `(${b.unposted})`}
														</a>
													{/if}
												</td>
											{/if}
											<td class="px-2 py-1 break-words">{item.text ?? ''}</td>
											<td class="px-2 py-1">
												{#if item.state}
													<Badge variant="outline">{r.states[item.state]}</Badge>
												{:else if item.later}
													<Badge variant="outline">{r.atBankLater}</Badge>
												{/if}
											</td>
											<td class="amount px-2 py-1">{showApi(item.amount)}</td>
										</tr>
									{/each}
								</tbody>
								<tfoot>
									<tr class="font-medium">
										<th
											scope="row"
											colspan={list.id === 'book-only' ? 4 : 3}
											class="px-2 py-1 text-left font-medium"
										>
											{r.sum}
										</th>
										<td class="amount px-2 py-1">{showApi(list.sum ?? '0')}</td>
									</tr>
								</tfoot>
							</table>
						</div>
						{#if list.count > list.items.length}
							<p class="text-xs text-muted-foreground">{r.cut(list.items.length, list.count)}</p>
						{/if}
					</section>
				{/if}
			{/each}
		{/if}
	{/if}
</div>
