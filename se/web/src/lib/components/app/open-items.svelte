<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What is open of invoices: by age for each party, the invoices themselves,
and what the accounts in the books say.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';

	let {
		report,
		party,
		invoiceHref
	}: {
		report: Schemas['OpenItemsReport'];
		/** What the parties are called: "Kund". */
		party: string;
		invoiceHref: (id: string) => string;
	} = $props();

	const t = $derived(i18n.t);
	const o = $derived(t.openItems);
	const show = (text: string) => formatApi(text, { language: i18n.language });
	const some = (text: string) => (text === '0.00' ? '' : show(text));
	const differs = $derived(report.difference !== undefined && report.difference !== '0.00');
</script>

{#if differs}
	<Alert.Root>
		<Alert.Title>
			{o.differsTitle(show((report.difference ?? '0.00').replace('-', '')))}
		</Alert.Title>
		<Alert.Description>{o.differs}</Alert.Description>
	</Alert.Root>
{/if}

{#if report.parties.length === 0}
	<p class="text-sm text-muted-foreground" role="status">{o.nothing}</p>
{:else}
	<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
	<div
		class="overflow-x-auto rounded-lg border"
		role="region"
		aria-labelledby="ages-caption"
		tabindex="0"
	>
		<table class="w-full min-w-[48rem] text-sm">
			<caption id="ages-caption" class="px-2 py-2 text-left font-medium">{o.byAge}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-y">
					<th scope="col" class="px-2 py-2 font-medium">{party}</th>
					{#each o.ages as age (age)}
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{age}</th>
					{/each}
					<th scope="col" class="amount w-32 px-2 py-2 font-medium">{o.sum}</th>
				</tr>
			</thead>
			<tbody>
				{#each report.parties as one (one.id ?? '')}
					<tr class="border-b">
						<th scope="row" class="px-2 py-1 text-left font-normal">
							{#if one.number}<span class="font-mono">{one.number}</span>{/if}
							{one.name}
						</th>
						{#each one.ages as amount, index (index)}
							<td class="amount px-2 py-1">{some(amount)}</td>
						{/each}
						<td class="amount px-2 py-1">{show(one.value)}</td>
					</tr>
				{/each}
			</tbody>
			<tfoot class="bg-muted/50 font-medium">
				<tr>
					<th scope="row" class="px-2 py-2 text-left font-medium">{o.sum}</th>
					{#each report.ages as amount, index (index)}
						<td class="amount px-2 py-2">{show(amount)}</td>
					{/each}
					<td class="amount px-2 py-2" data-testid="open-total">{show(report.total)}</td>
				</tr>
			</tfoot>
		</table>
	</div>

	<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
	<div
		class="overflow-x-auto rounded-lg border"
		role="region"
		aria-labelledby="items-caption"
		tabindex="0"
	>
		<table class="w-full min-w-[44rem] text-sm">
			<caption id="items-caption" class="px-2 py-2 text-left font-medium">{o.items}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-y">
					<th scope="col" class="px-2 py-2 font-medium">{t.invoices.number}</th>
					<th scope="col" class="w-28 px-2 py-2 font-medium">{t.invoices.date}</th>
					<th scope="col" class="w-28 px-2 py-2 font-medium">{t.invoices.due}</th>
					<th scope="col" class="amount w-24 px-2 py-2 font-medium">{o.overdue}</th>
					<th scope="col" class="amount w-36 px-2 py-2 font-medium">{t.invoices.total}</th>
					<th scope="col" class="amount w-36 px-2 py-2 font-medium">{t.invoices.list.open}</th>
				</tr>
			</thead>
			{#each report.parties as one (one.id ?? '')}
				<tbody>
					<tr class="border-b bg-muted/30">
						<th scope="rowgroup" colspan="6" class="px-2 py-1 text-left font-medium">
							{#if one.number}<span class="font-mono">{one.number}</span>{/if}
							{one.name}
						</th>
					</tr>
					{#each one.items as item (item.id)}
						<tr class="border-b">
							<td class="px-2 py-1">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved by the caller -->
								<a class="font-mono underline-offset-4 hover:underline" href={invoiceHref(item.id)}>
									{item.number}
								</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
								{#if item.credit}{t.invoices.creditShort}{/if}
							</td>
							<td class="px-2 py-1 font-mono">{item.date}</td>
							<td class="px-2 py-1 font-mono">{item.due ?? ''}</td>
							<td class="amount px-2 py-1">{item.overdue > 0 ? item.overdue : ''}</td>
							<td class="amount px-2 py-1">
								{item.credit ? '−' : ''}{show(item.total)}
								{item.currency !== report.currency ? item.currency : ''}
							</td>
							<td class="amount px-2 py-1">{show(item.value)}</td>
						</tr>
					{/each}
				</tbody>
			{/each}
		</table>
	</div>
{/if}

{#if report.accounts.length > 0 && report.ledger !== undefined}
	<table class="max-w-xl text-sm">
		<caption class="py-2 text-left font-medium">{o.compared}</caption>
		<tbody>
			{#each report.accounts as account (account.id)}
				<tr>
					<th scope="row" class="py-0.5 text-left font-normal">
						<span class="font-mono">{account.number}</span>
						{account.name}
					</th>
					<td class="amount w-36 py-0.5">{show(account.balance)}</td>
				</tr>
			{/each}
			<tr>
				<th scope="row" class="py-0.5 text-left font-normal">{o.openInvoices}</th>
				<td class="amount py-0.5">{show(report.total)}</td>
			</tr>
			{#if report.not_in_books !== undefined}
				<tr>
					<th scope="row" class="py-0.5 pr-4 text-left font-normal">{o.notInBooks}</th>
					<td class="amount py-0.5" data-testid="open-not-in-books">{show(report.not_in_books)}</td>
				</tr>
			{/if}
			<tr class="border-t font-medium">
				<th scope="row" class="py-0.5 text-left font-medium">{t.common.difference}</th>
				<td class="amount py-0.5" data-testid="open-difference">
					{show(report.difference ?? '0.00')}
				</td>
			</tr>
		</tbody>
	</table>
{/if}
