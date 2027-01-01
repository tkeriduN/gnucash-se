<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What is to be paid to the suppliers, the first to pay first. The money is
sent at the bank; here it is said that it was, for several invoices in one
go. Each becomes a payment of its own, as each is a line on the account.
-->
<script lang="ts">
	import { SvelteMap, SvelteSet } from 'svelte/reactivity';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import DateField from '#lib/components/app/date-field.svelte';
	import PaymentDialog from '#lib/components/app/payment-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { choosable, loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import type { Way } from '#lib/invoices/payment.js';
	import { isPayable, payTo } from '#lib/invoices/supplier-invoice.js';
	import { formatAmount, formatApi, fromApi, sum } from '#lib/money.js';
	import type { PageProps } from './$types';

	type Row = Schemas['SupplierInvoiceRow'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const s = $derived(t.supplierInvoices);
	const y = $derived(t.payments);
	const mayIssue = $derived(company.can('invoices.issue'));
	const own = $derived(company.info?.currency ?? '');

	let invoicing = $state.raw<Invoicing | null>(null);
	let series = $state<string[]>([]);
	let rows = $state.raw<Row[]>([]);
	let loaded = $state(false);
	let failure = $state('');
	const chosen = new SvelteSet<string>();
	/** What was wrong with the payment of an invoice, by its id. */
	const refused = new SvelteMap<string, string>();
	let date = $state('');
	let account = $state('');
	let paying = $state(false);
	let dialog = $state<{
		openWith: (of: { id: string; name: string }, chosen: readonly string[], type?: Way) => void;
	}>();

	async function load() {
		try {
			// All of them: what is not shown might be paid too late.
			const all: Row[] = [];
			let after = '';
			do {
				const page = await unwrap(
					api.GET('/companies/{company}/supplier-invoices', {
						params: {
							path: { company: params.company },
							query: { open: true, order: 'due', limit: 200, ...(after ? { after } : {}) }
						}
					})
				);
				all.push(...page.items);
				after = page.next ?? '';
			} while (after);
			rows = all;
			for (const id of [...chosen]) if (!all.some((row) => row.id === id)) chosen.delete(id);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		const info = company.info;
		if (!info) return;
		untrack(() => {
			chosen.clear();
			void load();
			if (company.can('invoices.issue'))
				void Promise.all([
					loadInvoicing(info),
					unwrap(api.GET('/companies/{company}/series', { params: { path: { company: info.id } } }))
				]).then(
					([context, codes]) => {
						invoicing = context;
						series = codes.items.map((entry) => entry.code);
					},
					(error) => (failure = describeFailure(error).message)
				);
		});
	});

	const payable = $derived(rows.filter((row) => isPayable(row, own)));
	const picked = $derived(payable.filter((row) => chosen.has(row.id)));
	const amount = (some: readonly Row[]) =>
		formatAmount(sum(some.map((row) => fromApi(row.open))), { language: i18n.language });
	const late = (row: Row) => !row.credit && row.due !== undefined && row.due < today();
	const selectable = $derived(invoicing ? choosable(invoicing.accounts, [account]) : []);
	const bank = $derived.by(() => {
		const rule = invoicing?.rules.accounts.find((one) => one.key === 'bank');
		return (rule?.account && invoicing?.accounts.get(rule.account)?.number) || rule?.number || '';
	});

	/* The key of each payment is the same until it has been answered, so
	 * that a try after a lost answer does not pay the same invoice twice. */
	// eslint-disable-next-line svelte/prefer-svelte-reactivity -- nothing is shown from it
	const keys = new Map<string, string>();

	async function pay() {
		if (paying || picked.length === 0) return;
		paying = true;
		refused.clear();
		let done = 0;
		const when = date || today();
		for (const row of picked) {
			const what = `${row.id} ${row.open} ${when} ${account}`;
			const key = keys.get(what) ?? idempotencyKey();
			keys.set(what, key);
			try {
				await unwrap(
					api.POST('/companies/{company}/payments', {
						params: { path: { company: params.company }, header: { 'Idempotency-Key': key } },
						body: {
							type: 'payment',
							date: when,
							account: account || undefined,
							parts: [{ invoice: row.id, amount: row.open }]
						}
					})
				);
				chosen.delete(row.id);
				++done;
			} catch (error) {
				refused.set(row.id, describeFailure(error).message);
			}
		}
		if (done > 0) toast.success(s.paid(done));
		await load();
		paying = false;
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['supplier-invoices', 'payments'],
		() => load()
	);
</script>

<svelte:head><title>{s.toPay} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{s.toPay}</h1>
	<p class="max-w-prose text-sm text-muted-foreground">{s.toPayHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if rows.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{s.nothingToPay}</p>
	{:else if rows.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="relative overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="to-pay-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="to-pay-caption" class="sr-only">{s.toPay}</Table.Caption>
				<Table.Header>
					<Table.Row>
						{#if mayIssue}
							<Table.Head scope="col" class="w-9">
								<input
									type="checkbox"
									class="size-4 align-middle"
									aria-label={s.chooseAll}
									disabled={paying || payable.length === 0}
									checked={payable.length > 0 && picked.length === payable.length}
									indeterminate={picked.length > 0 && picked.length < payable.length}
									onchange={(event) => {
										const on = event.currentTarget.checked;
										for (const row of payable) {
											if (on) chosen.add(row.id);
											else chosen.delete(row.id);
										}
									}}
								/>
							</Table.Head>
						{/if}
						<Table.Head scope="col" class="w-28">{v.due}</Table.Head>
						<Table.Head scope="col">{s.supplier}</Table.Head>
						<Table.Head scope="col">{t.parties.payTo}</Table.Head>
						<Table.Head scope="col">{v.reference}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{v.list.open}</Table.Head>
						{#if mayIssue}
							<Table.Head scope="col" class="w-32">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each rows as row (row.id)}
						<Table.Row>
							{#if mayIssue}
								<Table.Cell class="align-top">
									{#if isPayable(row, own)}
										<input
											type="checkbox"
											class="size-4 align-middle"
											aria-label={y.chooseOne(`${row.number} ${row.name ?? ''}`.trim())}
											disabled={paying}
											checked={chosen.has(row.id)}
											onchange={(event) => {
												if (event.currentTarget.checked) chosen.add(row.id);
												else chosen.delete(row.id);
											}}
										/>
									{/if}
								</Table.Cell>
							{/if}
							<Table.Cell class="align-top font-mono {late(row) ? 'text-destructive' : ''}">
								{row.due ?? ''}
								{#if late(row)}<span class="sr-only">{v.states.overdue}</span>{/if}
							</Table.Cell>
							<Table.Cell class="align-top whitespace-normal">
								{row.name ?? ''}
								<a
									class="font-mono underline-offset-4 hover:underline"
									href={resolve('/c/[company]/supplier-invoices/[invoice]', {
										company: params.company,
										invoice: row.id
									})}
								>
									{row.number}
								</a>
								{#if row.credit}{v.creditShort}{/if}
								{#if refused.has(row.id)}
									<span class="block text-xs text-destructive" role="alert">
										{refused.get(row.id)}
									</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="align-top font-mono">
								{row.credit ? '' : payTo(row.pay_to)}
								{#if row.pay_to_changed && !row.credit}
									<span class="block font-sans text-xs text-warning">
										{s.payToChanged}
									</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="align-top font-mono">
								{row.credit ? '' : (row.reference ?? row.number)}
							</Table.Cell>
							<Table.Cell class="amount align-top">
								{row.credit ? '−' : ''}{formatApi(row.open, { language: i18n.language })}
								{row.currency !== own ? row.currency : ''}
							</Table.Cell>
							{#if mayIssue}
								<Table.Cell class="py-0">
									<Button
										variant="ghost"
										size="sm"
										disabled={!invoicing || paying}
										aria-label={s.otherwiseOne(row.number)}
										onclick={() =>
											dialog?.openWith(
												{ id: row.supplier, name: row.name ?? '' },
												[row.id],
												row.credit ? 'offset' : 'payment'
											)}
									>
										{s.otherwise}
									</Button>
								</Table.Cell>
							{/if}
						</Table.Row>
					{/each}
				</Table.Body>
				<Table.Footer>
					<Table.Row>
						<Table.Cell colspan={mayIssue ? 5 : 4}>{t.openItems.sum}</Table.Cell>
						<Table.Cell class="amount" data-testid="to-pay-total">{amount(payable)}</Table.Cell>
						{#if mayIssue}<Table.Cell />{/if}
					</Table.Row>
				</Table.Footer>
			</Table.Root>
		</div>

		{#if mayIssue && invoicing}
			<form
				class="flex flex-wrap items-start gap-4 rounded-lg border bg-card p-4"
				novalidate
				onsubmit={(event) => {
					event.preventDefault();
					void pay();
				}}
			>
				<DateField
					id="to-pay-date"
					class="w-40"
					label={s.paidOn}
					placeholder={today()}
					bind:value={date}
				/>
				<div class="flex w-48 flex-col gap-1.5">
					<Label id="to-pay-account-label" for="to-pay-account">{s.paidFrom}</Label>
					<AccountCombobox
						id="to-pay-account"
						accounts={selectable}
						emptyText={t.vouchers.noAccount}
						labelledby="to-pay-account-label"
						describedby="to-pay-account-help"
						bind:value={account}
					/>
					<p id="to-pay-account-help" class="text-xs text-muted-foreground">
						{y.accountHelp(bank)}
					</p>
				</div>
				<div class="ml-auto flex flex-col items-end gap-1.5">
					<p class="text-sm" aria-live="polite">{s.picked(picked.length, amount(picked))}</p>
					<Button type="submit" disabled={paying || picked.length === 0}>{s.registerPaid}</Button>
				</div>
			</form>
		{/if}
	{/if}
</div>

{#if invoicing}
	<PaymentDialog
		bind:this={dialog}
		companyId={params.company}
		{invoicing}
		{series}
		kind="supplier"
		onsaved={load}
	/>
{/if}
