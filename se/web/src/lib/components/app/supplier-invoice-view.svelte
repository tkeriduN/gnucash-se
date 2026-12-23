<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice from a supplier that has been entered: what it says, how it was
posted, what has settled it, and what can be done with it.
-->
<script lang="ts">
	import Undo2Icon from '@lucide/svelte/icons/undo-2';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import type { Schemas } from '#lib/api/client.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Invoicing } from '#lib/invoices/books.js';
	import type { Way } from '#lib/invoices/payment.js';
	import { isChangeable, payTo } from '#lib/invoices/supplier-invoice.js';
	import { formatApi, fromApi } from '#lib/money.js';
	import BillState from './bill-state.svelte';
	import PaymentDialog from './payment-dialog.svelte';
	import UndoPaymentDialog from './undo-payment-dialog.svelte';
	import WithdrawDialog from './withdraw-dialog.svelte';

	type Bill = Schemas['SupplierInvoice'];

	let {
		companyId,
		invoicing,
		series,
		bill,
		onchanged,
		oncorrect
	}: {
		companyId: string;
		invoicing: Invoicing;
		series: readonly string[];
		bill: Bill;
		/** Something settled it, or was taken back: read it anew. */
		onchanged: () => void | Promise<void>;
		/** It is to be corrected, in the form. */
		oncorrect: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const s = $derived(t.supplierInvoices);
	const mayIssue = $derived(company.can('invoices.issue'));
	const show = (text: string | undefined) =>
		text ? formatApi(text, { language: i18n.language }) : '';
	const currency = $derived(bill.worked_out.currency ?? bill.currency ?? invoicing.currency);
	const open = $derived(fromApi(bill.open));
	const amounts = $derived(bill.worked_out.amounts);
	const supplier = $derived({ id: bill.supplier, name: bill.name ?? '' });
	const href = (id: string) =>
		resolve('/c/[company]/supplier-invoices/[invoice]', { company: companyId, invoice: id });
	const vatTitle = (code: string | undefined) =>
		invoicing.rules.purchases.find((one) => one.code === code)?.title ?? code ?? '';
	const accountOf = (id: string | undefined) => {
		const account = id ? invoicing.accounts.get(id) : undefined;
		return account ? `${account.number} ${account.name}` : '';
	};
	const facts = $derived(
		(
			[
				[v.date, bill.date ?? bill.worked_out.date],
				[v.due, bill.credit ? undefined : (bill.due ?? bill.worked_out.due)],
				[t.parties.payTo, payTo(bill.pay_to)],
				[v.reference, bill.reference],
				[
					v.rate(currency, invoicing.currency),
					currency === invoicing.currency ? undefined : show(bill.rate)
				],
				[t.payments.note, bill.note]
			] as [string, string | undefined][]
		).filter(([, value]) => value)
	);

	let paying = $state<{
		openWith: (of: { id: string; name: string }, chosen: readonly string[], type?: Way) => void;
	}>();
	let undoing = $state<{ ask: (id: string) => void }>();
	let withdrawing = $state<{ ask: (bill: Bill) => void }>();
</script>

<div class="flex min-w-0 flex-col gap-5">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="text-xl font-semibold">
			{bill.credit ? v.creditNumber(bill.number) : v.invoiceNumber(bill.number)}
		</h1>
		<span class="mr-auto">
			<BillState
				row={{ ...bill, total: amounts.total ?? bill.total, due: bill.due ?? bill.worked_out.due }}
			/>
			{#if bill.existing}<Badge variant="outline">{v.existing.badge}</Badge>{/if}
		</span>
		{#if mayIssue && isChangeable(bill)}
			<Button type="button" variant="outline" onclick={oncorrect}>{s.correct}</Button>
		{/if}
		{#if mayIssue && !bill.voided && bill.settled.length === 0 && bill.credit_notes.length === 0}
			<Button type="button" variant="outline" onclick={() => withdrawing?.ask(bill)}>
				{t.common.remove}
			</Button>
		{/if}
		{#if mayIssue && !bill.voided && open !== 0n}
			<Button
				type="button"
				onclick={() => paying?.openWith(supplier, [bill.id], bill.credit ? 'offset' : 'payment')}
			>
				{bill.credit ? v.settleCredit : v.pay}
			</Button>
		{/if}
	</div>

	<div class="grid items-start gap-6 rounded-lg border p-4 text-sm sm:grid-cols-2">
		<div>
			<h2 class="mb-1 text-xs font-medium text-muted-foreground">{s.supplier}</h2>
			<p class="font-medium">
				<a
					class="underline-offset-4 hover:underline"
					href="{resolve('/c/[company]/supplier-invoices', {
						company: companyId
					})}?supplier={bill.supplier}"
				>
					{bill.name ?? ''}
				</a>
			</p>
			<p class="text-muted-foreground">{s.serial(bill.serial)}</p>
		</div>
		<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1">
			{#each facts as [name, value] (name)}
				<dt class="text-muted-foreground">{name}</dt>
				<dd class="break-words">
					{value}
					{#if name === t.parties.payTo && bill.pay_to_changed}
						<span class="block text-xs text-warning">{s.payToChanged}</span>
					{/if}
				</dd>
			{/each}
			{#if bill.credits}
				<dt class="text-muted-foreground">{v.creditsInvoice}</dt>
				<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in href -->
				<dd><a class="underline" href={href(bill.credits)}>{v.showInvoice}</a></dd>
			{/if}
			{#if bill.voucher}
				<dt class="text-muted-foreground">{v.voucher}</dt>
				<dd>
					<a
						class="underline"
						href={resolve('/c/[company]/vouchers/[voucher]', {
							company: companyId,
							voucher: bill.voucher
						})}
					>
						{bill.voucher_label ?? t.vouchers.draft}
					</a>
				</dd>
			{:else if bill.worked_out.cash}
				<dt class="text-muted-foreground">{v.voucher}</dt>
				<dd>{t.cashMethod.whenPaid}</dd>
			{/if}
			<dt class="text-muted-foreground">{s.enteredBy}</dt>
			<dd>{localMoment(bill.made_at)} {bill.made_by ?? ''}</dd>
		</dl>
	</div>

	{#if bill.lines.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="bill-lines-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[36rem] text-sm">
				<caption id="bill-lines-caption" class="sr-only">{s.lines}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-2 py-2 font-medium">{t.common.account}</th>
						<th scope="col" class="px-2 py-2 font-medium">{t.common.text}</th>
						<th scope="col" class="w-32 px-2 py-2 font-medium">{v.vat}</th>
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{s.net}</th>
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{s.vatAmount}</th>
					</tr>
				</thead>
				<tbody>
					{#each bill.lines as line, index (index)}
						<tr class="border-b align-top last:border-b-0">
							<td class="px-2 py-1.5">{accountOf(line.account)}</td>
							<td class="px-2 py-1.5">{line.text ?? ''}</td>
							<td class="px-2 py-1.5">{vatTitle(line.vat)}</td>
							<td class="amount px-2 py-1.5">{show(amounts.lines[index]?.net)}</td>
							<td class="amount px-2 py-1.5">{show(amounts.lines[index]?.vat)}</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}

	<div class="grid items-start gap-6 sm:grid-cols-[3fr_2fr]">
		<div class="flex flex-col gap-4 text-sm">
			<section aria-labelledby="settled-title">
				<h2 id="settled-title" class="mb-2 font-medium">{v.settledTitle}</h2>
				{#if bill.settled.length === 0}
					<p class="text-muted-foreground">{bill.voided ? s.voidNote : v.notSettled}</p>
				{:else}
					<ul class="flex flex-col divide-y rounded-lg border">
						{#each bill.settled as one (one.id)}
							<li class="flex flex-wrap items-center gap-3 px-3 py-1.5">
								<span class="font-mono">{one.date}</span>
								<span class="mr-auto">
									{one.type === 'payment'
										? t.payments.supplier.payment
										: t.payments.types[one.type]}
								</span>
								<span class="amount">{show(one.amount)} {currency}</span>
								{#if mayIssue && one.type !== 'undone'}
									<Button
										variant="ghost"
										size="icon-sm"
										aria-label={t.payments.undoOne(one.date, show(one.amount))}
										onclick={() => undoing?.ask(one.id)}
									>
										<Undo2Icon aria-hidden="true" />
									</Button>
								{/if}
							</li>
						{/each}
					</ul>
				{/if}
			</section>
			{#if bill.credit_notes.length > 0}
				<section aria-labelledby="credits-title">
					<h2 id="credits-title" class="mb-2 font-medium">{v.creditNotes}</h2>
					<ul class="flex flex-col divide-y rounded-lg border">
						{#each bill.credit_notes as note (note.id)}
							<li class="flex items-center gap-3 px-3 py-1.5">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in href -->
								<a class="mr-auto underline" href={href(note.id)}>{note.number}</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
								<span class="amount">{show(note.total)} {currency}</span>
							</li>
						{/each}
					</ul>
				</section>
			{/if}
		</div>
		<dl class="grid grid-cols-[1fr_auto] gap-x-6 gap-y-1 rounded-lg border bg-card p-4 text-sm">
			{#if amounts.net !== undefined}
				<dt>{v.net}</dt>
				<dd class="amount">{show(amounts.net)}</dd>
				<dt>{v.vat}</dt>
				<dd class="amount">{show(amounts.vat)}</dd>
			{/if}
			{#if amounts.rounding !== undefined && amounts.rounding !== '0.00'}
				<dt>{v.rounding}</dt>
				<dd class="amount">{show(amounts.rounding)}</dd>
			{/if}
			<dt class="border-t pt-1 text-base font-semibold">{v.total}</dt>
			<dd class="amount border-t pt-1 text-base font-semibold">
				{show(amounts.total ?? bill.total)}
				{currency}
			</dd>
			{#if amounts.total_value !== undefined}
				<dt class="text-muted-foreground">{v.inOwnCurrency(invoicing.currency)}</dt>
				<dd class="amount text-muted-foreground">{show(amounts.total_value)}</dd>
			{/if}
			<dt class="border-t pt-2 font-medium">{v.list.open}</dt>
			<dd class="amount border-t pt-2 font-medium" data-testid="invoice-open">
				{show(bill.open)}
				{currency}
			</dd>
		</dl>
	</div>
</div>

<PaymentDialog
	bind:this={paying}
	{companyId}
	{invoicing}
	{series}
	kind="supplier"
	onsaved={() => onchanged()}
/>
<UndoPaymentDialog bind:this={undoing} {companyId} onundone={onchanged} />
<WithdrawDialog
	bind:this={withdrawing}
	{companyId}
	onwithdrawn={async (left: Bill | null) => {
		if (left) await onchanged();
		else await goto(resolve('/c/[company]/supplier-invoices', { company: companyId }));
	}}
/>
