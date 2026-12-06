<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

One account of the ledger, as a page of a bound account book: what the
account opens with, each entry in the order of dates with the balance
after it, and what it closes with.
-->
<script lang="ts">
	import { resolve } from '$app/paths';
	import type { Schemas } from '#lib/api/client.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, fromApi, zero } from '#lib/money.js';

	let {
		companyId,
		account,
		opening,
		debit,
		credit,
		closing,
		lines,
		complete = true,
		currency
	}: {
		companyId: string;
		account: Schemas['Account'];
		opening: string;
		debit: string;
		credit: string;
		closing: string;
		lines: readonly Schemas['LedgerLine'][];
		/** False while more lines are to come: the closing balance is not
		 *  below the last line shown. */
		complete?: boolean;
		/** The company's currency. */
		currency: string;
	} = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.reports);
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const foreign = $derived(account.currency !== currency);
	const columns = $derived(foreign ? 8 : 7);
	const title = $derived(account.number ? `${account.number} ${account.name}` : account.name);
</script>

<section class="ledger-account flex flex-col gap-2" aria-labelledby="ledger-{account.id}">
	<h2 id="ledger-{account.id}" class="text-base font-semibold">
		<span class="font-mono">{account.number}</span>
		{account.name}
		{#if foreign}<span class="text-sm font-normal text-muted-foreground">
				({account.currency})
			</span>{/if}
	</h2>
	<div class="overflow-x-auto rounded-lg border print:overflow-visible print:border-0">
		<table class="w-full min-w-[46rem] text-sm">
			<caption class="sr-only">{r.ledgerCaption(title)}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="w-28 px-2 py-2 font-medium">{t.common.date}</th>
					<th scope="col" class="w-24 px-2 py-2 font-medium">{r.voucher}</th>
					<th scope="col" class="px-2 py-2 font-medium">{t.common.text}</th>
					<th scope="col" class="w-32 px-2 py-2 font-medium">{r.counterAccounts}</th>
					{#if foreign}
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">
							{r.inCurrency(account.currency)}
						</th>
					{/if}
					<th scope="col" class="amount w-28 px-2 py-2 font-medium">{t.common.debit}</th>
					<th scope="col" class="amount w-28 px-2 py-2 font-medium">{t.common.credit}</th>
					<th scope="col" class="amount w-32 px-2 py-2 font-medium">{t.common.balance}</th>
				</tr>
			</thead>
			<tbody>
				<tr class="border-b">
					<th scope="row" colspan={columns - 1} class="px-2 py-1.5 text-left font-medium">
						{r.opening}
					</th>
					<td class="amount px-2 py-1.5">{show(fromApi(opening))}</td>
				</tr>
				{#each lines as line, index (index)}
					{@const amount = fromApi(line.amount)}
					{@const label = line.voucher ?? r.unposted}
					<tr class={line.posted ? 'border-b' : 'border-b text-muted-foreground'}>
						<td class="px-2 py-1 font-mono">{line.date}</td>
						<td class="px-2 py-1">
							<a
								class="underline-offset-2 hover:underline"
								href={resolve('/c/[company]/vouchers/[voucher]', {
									company: companyId,
									voucher: line.voucher_id
								})}
								aria-label={r.openVoucher(label, line.date)}
							>
								{#if line.voucher}
									<span class="font-mono">{line.voucher}</span>
								{:else}
									<Badge variant="outline">{r.unposted}</Badge>
								{/if}
							</a>
						</td>
						<td class="px-2 py-1">{line.text}</td>
						<td class="px-2 py-1 font-mono text-xs">{line.counter_accounts.join(', ')}</td>
						{#if foreign}
							<td class="amount px-2 py-1">
								{line.foreign_amount ? show(fromApi(line.foreign_amount)) : ''}
							</td>
						{/if}
						<td class="amount px-2 py-1">{amount > zero ? show(amount) : ''}</td>
						<td class="amount px-2 py-1">{amount < zero ? show(-amount) : ''}</td>
						<td class="amount px-2 py-1">{show(fromApi(line.balance))}</td>
					</tr>
				{/each}
			</tbody>
			{#if complete}
				<tfoot class="font-medium">
					<tr class="border-b">
						<th scope="row" colspan={columns - 3} class="px-2 py-1.5 text-left font-medium">
							{r.periodSums}
						</th>
						<td class="amount px-2 py-1.5">{show(fromApi(debit))}</td>
						<td class="amount px-2 py-1.5">{show(fromApi(credit))}</td>
						<td></td>
					</tr>
					<tr class="bg-muted/50">
						<th scope="row" colspan={columns - 1} class="px-2 py-1.5 text-left font-medium">
							{r.closing}
						</th>
						<td class="amount px-2 py-1.5">{show(fromApi(closing))}</td>
					</tr>
				</tfoot>
			{/if}
		</table>
	</div>
</section>
