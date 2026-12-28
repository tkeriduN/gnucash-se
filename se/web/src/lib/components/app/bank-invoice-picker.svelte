<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The invoices that a line of a bank statement pays, chosen by hand: one or
several of those that are not paid, each with how much of it. What is sent
is entered as a payment in one step with the match. Invoices in another
currency are not offered here: what they are worth is said where they are
paid, and the voucher of that is then held against the line.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { SvelteMap } from 'svelte/reactivity';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import { leftOf, type BankLine, type NewBankMatch } from '#lib/bank/bank.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, fromApi, parseAmount, toApi, zero } from '#lib/money.js';
	import { typed } from '#lib/vouchers/draft.js';
	import NativeSelect from './native-select.svelte';

	type Row = {
		id: string;
		number: string;
		name: string;
		due: string;
		credit: boolean;
		open: bigint;
	};
	type Props = {
		companyId: string;
		line: BankLine;
		/** The company's currency. */
		currency: string;
		/** Sends the match; it fails as the server's answer does. */
		onchosen: (match: NewBankMatch) => Promise<void>;
	};
	let { companyId, line, currency, onchosen }: Props = $props();

	const t = $derived(i18n.t);
	const b = $derived(t.bank);
	const left = $derived(leftOf(line));
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	/* Money that came in is most often from a customer. */
	let side = $state<'customers' | 'suppliers'>(
		untrack(() => (left < zero ? 'suppliers' : 'customers'))
	);
	let typing = $state('');
	let search = $state('');
	let rows = $state<Row[]>([]);
	let foreign = $state(0);
	let loaded = $state(false);
	let failure = $state('');
	let sending = $state(false);
	/** What is typed for each invoice that is chosen. */
	const chosen = new SvelteMap<string, string>();
	/** Those that were chosen stay in sight when the search is another one. */
	const kept = new SvelteMap<string, Row>();

	let asked = 0;
	async function load() {
		const mine = ++asked;
		const query = { open: true, limit: 50, ...(search ? { text: search } : {}) };
		try {
			const found =
				side === 'customers'
					? (
							await unwrap(
								api.GET('/companies/{company}/invoices', {
									params: { path: { company: companyId }, query: { ...query, state: 'issued' } }
								})
							)
						).items.map((one) => ({ ...one, number: one.number ?? '' }))
					: (
							await unwrap(
								api.GET('/companies/{company}/supplier-invoices', {
									params: { path: { company: companyId }, query: { ...query, order: 'due' } }
								})
							)
						).items.filter((one) => !one.voided);
			if (mine !== asked) return;
			const usable = found.filter(
				(one) => (one.currency ?? currency) === currency && one.open !== undefined
			);
			foreign = found.length - usable.length;
			rows = usable
				.map((one) => ({
					id: one.id,
					number: one.number,
					name: one.name ?? '',
					due: one.due ?? '',
					credit: one.credit,
					open: fromApi(one.open ?? '0')
				}))
				.filter((one) => one.open > zero);
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			rows = [];
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		void [search, side, companyId];
		untrack(() => void load());
	});

	const listed = $derived([
		...[...kept.values()].filter((one) => !rows.some((row) => row.id === one.id)),
		...rows
	]);

	function toggle(row: Row, on: boolean) {
		if (on) {
			chosen.set(row.id, typed(row.open));
			kept.set(row.id, row);
		} else {
			chosen.delete(row.id);
			kept.delete(row.id);
		}
	}

	/* What an invoice moves on the bank account: a customer pays in, a
	 * supplier is paid; a credit note goes the other way. */
	const signOf = (row: Row) => ((side === 'customers') !== row.credit ? 1n : -1n);
	const total = $derived.by(() => {
		let all = zero;
		for (const [id, text] of chosen) {
			const row = kept.get(id);
			if (row) all += signOf(row) * (parseAmount(text) ?? zero);
		}
		return all;
	});

	async function send() {
		if (sending || chosen.size === 0) return;
		failure = '';
		const parts = [];
		for (const [id, text] of chosen) {
			const amount = parseAmount(text);
			if (amount === null || amount <= zero) {
				failure = t.vouchers.problems['line.amount-invalid'];
				document.getElementById(`bank-part-${id}`)?.focus();
				return;
			}
			// One invoice alone takes what the line has: all of it, or a part. An amount that
			// somebody has typed is sent, and has to be what the line has.
			const untouched = chosen.size === 1 && amount === kept.get(id)?.open;
			parts.push(untouched ? { invoice: id } : { invoice: id, amount: toApi(amount) });
		}
		sending = true;
		try {
			await onchosen({
				how: 'payment',
				lines: [{ line: line.id, amount: toApi(left) }],
				settles: { parts }
			});
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			sending = false;
		}
	}
</script>

<div class="flex min-w-0 flex-col gap-3">
	<p class="max-w-prose text-sm text-muted-foreground">{b.invoicesHelp}</p>
	<search class="flex flex-wrap items-end gap-3">
		<div class="flex flex-col gap-1.5">
			<Label for="bank-invoice-side">{b.invoiceSideLabel}</Label>
			<NativeSelect
				id="bank-invoice-side"
				class="w-48"
				bind:value={side}
				onchange={() => {
					chosen.clear();
					kept.clear();
				}}
			>
				<option value="customers">{b.invoiceSides.customers}</option>
				<option value="suppliers">{b.invoiceSides.suppliers}</option>
			</NativeSelect>
		</div>
		<form
			class="flex min-w-48 flex-1 flex-col gap-1.5"
			onsubmit={(event) => {
				event.preventDefault();
				search = typing.trim();
			}}
		>
			<Label for="bank-invoice-search">{b.invoiceSearch}</Label>
			<Input
				id="bank-invoice-search"
				type="search"
				class="max-w-80"
				autocomplete="off"
				spellcheck="false"
				bind:value={typing}
				onchange={() => (search = typing.trim())}
			/>
		</form>
	</search>
	{#if loaded && listed.length === 0}
		<p class="text-sm text-muted-foreground" role="status">{b.noOpenInvoices}</p>
	{:else if listed.length > 0}
		<ul class="flex flex-col divide-y rounded-lg border" aria-label={b.ways.invoices}>
			{#each listed as row (row.id)}
				<li class="flex flex-wrap items-center gap-x-3 gap-y-1 px-3 py-1.5 text-sm">
					<Checkbox
						checked={chosen.has(row.id)}
						onCheckedChange={(on: boolean) => toggle(row, on)}
						aria-label={b.chooseInvoice([row.number, row.name].filter(Boolean).join(' '))}
					/>
					<span class="w-24 font-mono break-all">{row.number}</span>
					<span class="min-w-32 flex-1 break-words">{row.name || '–'}</span>
					<span class="font-mono text-muted-foreground">{row.due}</span>
					{#if chosen.has(row.id) && chosen.size > 1}
						<Input
							id="bank-part-{row.id}"
							class="amount w-32"
							inputmode="decimal"
							autocomplete="off"
							aria-label={b.partAmount(row.number)}
							value={chosen.get(row.id)}
							oninput={(event: Event) =>
								chosen.set(row.id, (event.currentTarget as HTMLInputElement).value)}
						/>
					{:else}
						<span class="amount w-32 text-right">{show(signOf(row) * row.open)}</span>
					{/if}
				</li>
			{/each}
		</ul>
	{/if}
	{#if foreign > 0}
		<p class="text-xs text-muted-foreground">{b.foreignLeftOut}</p>
	{/if}
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}
	<div class="flex flex-wrap items-center gap-3">
		<Button type="button" disabled={sending || chosen.size === 0} onclick={send}>
			{b.enterPayment}
		</Button>
		{#if chosen.size > 0}
			<p class="text-sm" role="status">{b.chosenSum(show(total), show(left))}</p>
		{/if}
	</div>
</div>
