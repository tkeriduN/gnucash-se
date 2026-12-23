<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The cash method: the invoices that were not paid on the last day of a
fiscal year, to be entered in the books on that day, and what has been
entered. Nothing at all for a company that has never had that method.
-->
<script lang="ts">
	import Undo2Icon from '@lucide/svelte/icons/undo-2';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';
	import ConfirmDialog from './confirm-dialog.svelte';
	import NativeSelect from './native-select.svelte';

	type Plan = Schemas['CashClosingPlan'];
	type Closing = Schemas['CashClosing'];

	let { companyId, ends }: { companyId: string; ends: readonly string[] } = $props();

	const t = $derived(i18n.t);
	const c = $derived(t.cashMethod);
	const mayIssue = $derived(company.can('invoices.issue'));
	const show = (text: string) => formatApi(text, { language: i18n.language });

	let plan = $state.raw<Plan | null>(null);
	let year = $state('');
	let failure = $state('');
	let busy = $state(false);
	let asked = 0;

	const days = $derived(
		[...new Set([...ends, ...(plan ? [plan.date, ...plan.due] : [])])].sort().reverse()
	);
	const sides = $derived(
		plan
			? (
					[
						['customers', plan.customers],
						['suppliers', plan.suppliers]
					] as const
				).filter(([, side]) => side.invoices.length > 0)
			: []
	);
	const ended = $derived(plan !== null && plan.date < today());

	/** What there is of a year, or without one of the first that has something
	 *  left. */
	export async function load(date?: string) {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/cash-closing', {
					params: { path: { company: companyId }, query: date ? { date } : {} }
				})
			);
			if (mine !== asked) return;
			plan = read;
			year = read.date;
			failure = '';
		} catch (error) {
			if (mine === asked) failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void companyId;
		untrack(() => void load());
	});

	async function enter() {
		if (busy || !plan) return;
		busy = true;
		const date = plan.date;
		try {
			await unwrap(
				api.POST('/companies/{company}/cash-closing', {
					params: {
						path: { company: companyId },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { date, etag: plan.etag }
				})
			);
			toast.success(c.entered);
			await load(date);
			await tick();
			document.getElementById('unpaid-title')?.focus();
		} catch (error) {
			const said = describeFailure(error);
			if (said.conflict) await load(date);
			failure = said.message;
		} finally {
			busy = false;
		}
	}

	let asking = $state<{ ask: (closing: Closing) => void }>();
	async function takeBack(closing: Closing) {
		await unwrap(
			api.DELETE('/companies/{company}/cash-closing/{closing}', {
				params: {
					path: { company: companyId, closing: closing.id },
					header: { 'If-Match': `"${closing.etag}"` }
				}
			})
		);
		toast.success(c.takenBack);
		await load(closing.date);
	}
</script>

{#if plan && (plan.cash || plan.due.length > 0 || plan.made.length > 0)}
	<section class="flex flex-col gap-3" aria-labelledby="unpaid-title">
		<div class="flex flex-wrap items-end justify-between gap-3">
			<h2 id="unpaid-title" tabindex="-1" class="text-base font-semibold outline-none">
				{c.title}
			</h2>
			<div class="flex items-center gap-2">
				<Label for="unpaid-year">{t.fiscalYears.last}</Label>
				<NativeSelect
					id="unpaid-year"
					class="w-36 font-mono"
					value={year}
					onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
						void load(event.currentTarget.value)}
				>
					{#each days as day (day)}<option value={day}>{day}</option>{/each}
				</NativeSelect>
			</div>
		</div>
		<p class="text-sm text-muted-foreground">{c.intro}</p>

		{#if failure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		<p class="text-sm" role="status">
			{#if !plan.cash && sides.length === 0}
				{c.notCash}
			{:else if sides.length === 0}
				{ended ? c.nothing(plan.date) : c.notEnded(plan.date)}
			{:else if plan.posted}
				{c.posted(plan.date)}
			{:else if !ended}
				{c.notEnded(plan.date)}
			{:else}
				{c.stillDue(plan.date)}.
			{/if}
		</p>

		{#each sides as [of, side] (of)}
			<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
			<div
				class="overflow-x-auto rounded-lg border"
				role="region"
				aria-labelledby="unpaid-{of}"
				tabindex="0"
			>
				<table class="w-full min-w-[36rem] text-sm">
					<caption id="unpaid-{of}" class="px-3 py-2 text-left font-medium">{c[of]}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-y">
							<th scope="col" class="px-3 py-2 font-medium">{t.invoices.number}</th>
							<th scope="col" class="px-3 py-2 font-medium">
								{of === 'customers' ? t.invoices.customer : t.supplierInvoices.supplier}
							</th>
							<th scope="col" class="w-28 px-3 py-2 font-medium">{t.invoices.date}</th>
							<th scope="col" class="amount w-36 px-3 py-2 font-medium">{c.open}</th>
							<th scope="col" class="amount w-36 px-3 py-2 font-medium">{c.value}</th>
						</tr>
					</thead>
					<tbody>
						{#each side.invoices as one (one.invoice)}
							<tr class="border-b">
								<td class="px-3 py-1">
									<a
										class="font-mono underline-offset-4 hover:underline"
										href={resolve(
											of === 'customers'
												? '/c/[company]/invoices/[invoice]'
												: '/c/[company]/supplier-invoices/[invoice]',
											{ company: companyId, invoice: one.invoice }
										)}
									>
										{one.number}
									</a>
									{#if one.credit}{t.invoices.creditShort}{/if}
								</td>
								<td class="px-3 py-1">{one.name}</td>
								<td class="px-3 py-1 font-mono">{one.date}</td>
								<td class="amount px-3 py-1">{show(one.open)} {one.currency}</td>
								<td class="amount px-3 py-1">{show(one.value)}</td>
							</tr>
						{/each}
					</tbody>
					<tfoot class="bg-muted/50 font-medium">
						<tr>
							<th scope="row" colspan="4" class="px-3 py-2 text-left font-medium">
								{t.openItems.sum}
							</th>
							<td class="amount px-3 py-2">{show(side.total)}</td>
						</tr>
					</tfoot>
				</table>
			</div>
		{/each}

		{#if mayIssue && ended && !plan.posted && sides.length > 0}
			<div class="flex flex-wrap items-center gap-3">
				<Button type="button" disabled={busy} onclick={enter}>{c.enter}</Button>
				<p class="text-sm text-muted-foreground">{c.enterHelp}</p>
			</div>
		{/if}

		{#if plan.made.length > 0}
			<h3 class="text-sm font-medium">{c.made}</h3>
			<ul class="flex flex-col divide-y rounded-lg border text-sm">
				{#each plan.made as one (one.id)}
					<li class="flex flex-wrap items-center gap-x-4 gap-y-1 px-3 py-1.5">
						<span class="mr-auto">{c[one.of]}</span>
						<span class="text-muted-foreground">{c.count}: {one.invoices}</span>
						<span class="amount">{show(one.total)}</span>
						{#if one.voucher}
							<a
								class="underline underline-offset-4"
								href={resolve('/c/[company]/vouchers/[voucher]', {
									company: companyId,
									voucher: one.voucher
								})}
							>
								{one.voucher_label ?? t.vouchers.draft}
							</a>
						{/if}
						{#if mayIssue && !one.voucher_label}
							<Button
								type="button"
								variant="ghost"
								size="icon-sm"
								title={c.takeBack}
								aria-label={c.takeBackOne(c[one.of], show(one.total))}
								onclick={() => asking?.ask(one)}
							>
								<Undo2Icon aria-hidden="true" />
							</Button>
						{/if}
					</li>
				{/each}
			</ul>
		{/if}
	</section>
{/if}

<ConfirmDialog
	bind:this={asking}
	title={() => c.takeBackTitle}
	body={c.takeBackBody}
	action={c.takeBack}
	confirmed={takeBack}
	onconflict={() => load(year)}
/>
