<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What an invoice comes to, as the server reckoned it.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';

	let {
		amounts,
		currency,
		own,
		credit = false
	}: {
		amounts: Schemas['InvoiceAmounts'];
		currency: string;
		/** The currency of the company. */
		own: string;
		credit?: boolean;
	} = $props();

	const v = $derived(i18n.t.invoices);
	const show = (text: string) => formatApi(text, { language: i18n.language });
	const foreign = $derived(currency !== own);
	const house = $derived(amounts.house_work);
</script>

<dl class="grid grid-cols-[1fr_auto] gap-x-6 gap-y-1 text-sm">
	{#if amounts.net !== undefined}
		<dt>{v.net}</dt>
		<dd class="amount">{show(amounts.net)}</dd>
	{/if}
	{#each amounts.vat as vat (vat.code)}
		<dt>
			{vat.rate > 0 ? v.vatOf(vat.title, show(vat.net)) : vat.title}
			{#if vat.note}<span class="block text-xs text-muted-foreground">{vat.note}</span>{/if}
		</dt>
		<dd class="amount">{show(vat.vat)}</dd>
	{/each}
	{#if amounts.rounding !== undefined && amounts.rounding !== '0.00'}
		<dt>{v.rounding}</dt>
		<dd class="amount">{show(amounts.rounding)}</dd>
	{/if}
	{#if house}
		<dt class="border-t pt-1">{v.total}</dt>
		<dd class="amount border-t pt-1">{show(amounts.total)}</dd>
		<dt>{i18n.t.houseWork.deductionOf(house.percent, show(house.labour))}</dt>
		<dd class="amount" data-testid="invoice-deduction">−{show(house.deduction)}</dd>
	{/if}
	<dt class="border-t pt-1 text-base font-semibold">{credit ? v.toCredit : v.toPay}</dt>
	<dd class="amount border-t pt-1 text-base font-semibold" data-testid="invoice-total">
		{show(house?.to_pay ?? amounts.total)}
		{currency}
	</dd>
	{#if foreign && amounts.total_value !== undefined}
		<dt class="text-muted-foreground">{v.inOwnCurrency(own)}</dt>
		<dd class="amount text-muted-foreground">{show(amounts.total_value)}</dd>
		{#if amounts.vat_value !== undefined}
			<dt class="text-muted-foreground">{v.vatInOwnCurrency}</dt>
			<dd class="amount text-muted-foreground">{show(amounts.vat_value)}</dd>
		{/if}
	{/if}
</dl>
