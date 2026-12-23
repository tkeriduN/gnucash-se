<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice that has been issued: what it says, what has settled it, and
what can be done with it. It cannot be changed, only credited.
-->
<script lang="ts">
	import BellIcon from '@lucide/svelte/icons/bell';
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import SendIcon from '@lucide/svelte/icons/send';
	import Undo2Icon from '@lucide/svelte/icons/undo-2';
	import { onDestroy } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Invoicing } from '#lib/invoices/books.js';
	import type { Way } from '#lib/invoices/payment.js';
	import { formatApi, fromApi } from '#lib/money.js';
	import { PdfOpener } from '#lib/reports/opener.svelte.js';
	import { pdfUrl } from '#lib/reports/pdf.js';
	import AgencyPaymentDialog from './agency-payment-dialog.svelte';
	import ConfirmDialog from './confirm-dialog.svelte';
	import InvoiceSendings from './invoice-sendings.svelte';
	import InvoiceState from './invoice-state.svelte';
	import InvoiceTotals from './invoice-totals.svelte';
	import LetterSender from './letter-sender.svelte';
	import PaymentDialog from './payment-dialog.svelte';
	import ReminderDialog from './reminder-dialog.svelte';
	import SentDialog from './sent-dialog.svelte';
	import UndoPaymentDialog from './undo-payment-dialog.svelte';

	type Invoice = Schemas['Invoice'];
	type Reminder = Schemas['Reminder'];

	let {
		companyId,
		invoicing,
		series,
		invoice,
		onchanged
	}: {
		companyId: string;
		invoicing: Invoicing;
		series: readonly string[];
		invoice: Invoice;
		/** Something settled it, or was taken back: read it anew. */
		onchanged: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const mayIssue = $derived(company.can('invoices.issue'));
	const mayWrite = $derived(company.can('invoices.write'));
	const show = (text: string | undefined) =>
		text ? formatApi(text, { language: i18n.language }) : '';
	const currency = $derived(invoice.worked_out.currency ?? invoice.currency ?? invoicing.currency);
	const open = $derived(fromApi(invoice.open ?? '0'));
	const customer = $derived({ id: invoice.customer ?? '', name: invoice.buyer?.name ?? '' });
	const href = (id: string) =>
		resolve('/c/[company]/invoices/[invoice]', { company: companyId, invoice: id });
	const h = $derived(t.houseWork);
	const house = $derived(invoice.house_work);
	const status = $derived(invoice.house_work_status);
	const workTitle = (code: string | undefined) =>
		invoicing.rules.house_works.find((work) => work.code === code)?.title ?? code ?? '';
	/** What a line is for, below its text. */
	const costOf = (line: Schemas['InvoiceLine']) =>
		house && line.cost && line.cost !== 'other'
			? [
					h.costs[line.cost],
					workTitle(line.work),
					line.hours && h.hoursOf(formatApi(line.hours, { language: i18n.language, decimals: 0 }))
				]
					.filter(Boolean)
					.join(', ')
			: '';
	/** What a decision left as it was with the customer is told below. */
	const settled = $derived(
		invoice.settled.filter(
			(one) => (one.type !== 'claim' && one.type !== 'repaid') || one.amount !== '0.00'
		)
	);
	const vatTitle = (code: string | undefined) =>
		invoicing.rules.sales.find((sale) => sale.code === code)?.title ?? code ?? '';
	/** What is told of it as a list of names and values. */
	const facts = $derived(
		(
			[
				[v.date, invoice.date ?? invoice.worked_out.date],
				[v.due, invoice.credit ? undefined : (invoice.due ?? invoice.worked_out.due)],
				[v.reference, invoice.reference],
				[v.deliveredFrom, invoice.delivered_from],
				[v.delivered, invoice.delivered],
				[v.order, invoice.order],
				[h.property, house?.property],
				[h.association, house?.association],
				[h.apartment, house?.apartment],
				[v.yourReference, invoice.your_reference],
				[v.ourReference, invoice.our_reference],
				[
					v.rate(currency, invoicing.currency),
					currency === invoicing.currency ? undefined : show(invoice.rate)
				]
			] as [string, string | undefined][]
		).filter(([, value]) => value)
	);

	const pdf = new PdfOpener();
	onDestroy(() => pdf.dispose());

	let failure = $state('');
	let crediting = $state(false);
	async function credit() {
		if (crediting) return;
		crediting = true;
		failure = '';
		try {
			const note = await unwrap(
				api.POST('/companies/{company}/invoices/{invoice}/credit-note', {
					params: {
						path: { company: companyId, invoice: invoice.id },
						header: { 'Idempotency-Key': idempotencyKey() }
					}
				})
			);
			toast.success(v.creditMade);
			await goto(href(note.id));
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			crediting = false;
		}
	}

	let paying = $state<{
		openWith: (of: { id: string; name: string }, chosen: readonly string[], type?: Way) => void;
	}>();
	const mayMail = $derived(mayIssue && company.can('mail.send') && company.server?.pdf !== false);
	const overdue = $derived(
		!invoice.credit && open > 0n && (invoice.due ?? invoice.worked_out.due ?? '9') < today()
	);
	let sender = $state<{ send: (invoice: Invoice, reminder?: Reminder) => Promise<void> }>();
	let marking = $state<{ ask: (invoice: Invoice, reminder?: Reminder) => void }>();
	let reminding = $state<{ openWith: (invoice: { id: string; number?: string }) => void }>();
	async function reminded(reminder: Reminder, send: boolean) {
		await onchanged();
		if (send) await sender?.send(invoice, reminder);
	}

	let repaying = $state<{ repay: (invoice: Invoice) => void }>();
	let undoing = $state<{ ask: (id: string) => void }>();
	let removing = $state<{ ask: (invoice: Invoice) => void }>();
	async function remove(one: Invoice) {
		await unwrap(
			api.DELETE('/companies/{company}/invoices/{invoice}', {
				params: {
					path: { company: companyId, invoice: one.id },
					header: { 'If-Match': `"${one.etag}"` }
				}
			})
		);
		toast.success(v.removedExisting);
		await goto(resolve('/c/[company]/invoices', { company: companyId }));
	}
</script>

<div class="mx-auto flex max-w-5xl flex-col gap-5">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="text-xl font-semibold">
			{invoice.credit
				? v.creditNumber(invoice.number ?? '')
				: v.invoiceNumber(invoice.number ?? '')}
		</h1>
		<span class="mr-auto">
			<InvoiceState
				row={{
					state: invoice.state,
					credit: invoice.credit,
					open: invoice.open,
					total: invoice.worked_out.amounts.total,
					to_pay: invoice.worked_out.amounts.house_work?.to_pay,
					due: invoice.due ?? invoice.worked_out.due
				}}
			/>
			{#if invoice.existing}<Badge variant="outline">{v.existing.badge}</Badge>{/if}
		</span>
		{#if !invoice.existing}
			<Button
				type="button"
				variant="outline"
				disabled={pdf.making || company.server?.pdf === false}
				onclick={() => pdf.open(pdfUrl(companyId, `/invoices/${invoice.id}/pdf`))}
			>
				<FileTextIcon aria-hidden="true" />
				{pdf.making ? t.mail.pdfMaking : t.mail.pdf}
			</Button>
		{/if}
		{#if mayMail && !invoice.existing}
			<Button type="button" variant="outline" onclick={() => sender?.send(invoice)}>
				<SendIcon aria-hidden="true" />
				{t.mail.send}
			</Button>
		{/if}
		{#if mayIssue && overdue}
			<Button type="button" variant="outline" onclick={() => reminding?.openWith(invoice)}>
				<BellIcon aria-hidden="true" />
				{v.reminders.remind}
			</Button>
		{/if}
		{#if mayWrite && !invoice.credit && !invoice.existing}
			<Button type="button" variant="outline" disabled={crediting} onclick={credit}>
				{v.credit}
			</Button>
		{/if}
		{#if mayIssue && invoice.existing && invoice.settled.length === 0}
			<Button type="button" variant="outline" onclick={() => removing?.ask(invoice)}>
				{t.common.remove}
			</Button>
		{/if}
		{#if mayIssue && open !== 0n}
			<Button
				type="button"
				onclick={() =>
					paying?.openWith(customer, [invoice.id], invoice.credit ? 'offset' : 'payment')}
			>
				{invoice.credit ? v.settleCredit : v.pay}
			</Button>
		{/if}
	</div>

	{#if failure || pdf.failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Description>{failure || pdf.failure}</Alert.Description>
		</Alert.Root>
	{/if}
	{#if pdf.blocked}
		<p class="text-sm" role="status">
			{t.mail.pdfBlocked}
			<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- a file of the browser's own -->
			<a href={pdf.blocked} target="_blank" rel="noopener" class="font-medium underline">
				{t.mail.pdfOpen}
			</a>
		</p>
	{/if}

	<div class="grid items-start gap-6 rounded-lg border p-4 sm:grid-cols-2">
		<div class="text-sm">
			<h2 class="mb-1 text-xs font-medium text-muted-foreground">{v.customer}</h2>
			{#if invoice.buyer}
				<p class="font-medium">
					<a
						class="underline-offset-4 hover:underline"
						href="{resolve('/c/[company]/invoices', {
							company: companyId
						})}?customer={invoice.customer}"
					>
						{invoice.buyer.name}
					</a>
				</p>
				<p class="whitespace-pre-line">{invoice.buyer.address.street ?? ''}</p>
				<p>{invoice.buyer.address.postal_code ?? ''} {invoice.buyer.address.city ?? ''}</p>
				<p>{invoice.buyer.address.country ?? ''}</p>
				{#if invoice.buyer.vat_number}<p class="font-mono">{invoice.buyer.vat_number}</p>{/if}
			{/if}
		</div>
		<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
			{#each facts as [name, value] (name)}
				<dt class="text-muted-foreground">{name}</dt>
				<dd>{value}</dd>
			{/each}
			{#if invoice.credits}
				<dt class="text-muted-foreground">{v.creditsInvoice}</dt>
				<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in href -->
				<dd><a class="underline" href={href(invoice.credits)}>{v.showInvoice}</a></dd>
			{/if}
			{#if invoice.voucher}
				<dt class="text-muted-foreground">{v.voucher}</dt>
				<dd>
					<a
						class="underline"
						href={resolve('/c/[company]/vouchers/[voucher]', {
							company: companyId,
							voucher: invoice.voucher
						})}
					>
						{invoice.voucher_label ?? t.vouchers.draft}
					</a>
				</dd>
			{:else if invoice.worked_out.cash}
				<dt class="text-muted-foreground">{v.voucher}</dt>
				<dd>{t.cashMethod.whenPaid}</dd>
			{/if}
			{#if invoice.issued_at}
				<dt class="text-muted-foreground">{v.issuedBy}</dt>
				<dd>{localMoment(invoice.issued_at)} {invoice.issued_by ?? ''}</dd>
			{/if}
		</dl>
	</div>

	{#if invoice.text}<p class="text-sm whitespace-pre-line">{invoice.text}</p>{/if}

	{#if invoice.lines.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="invoice-lines-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[40rem] text-sm">
				<caption id="invoice-lines-caption" class="sr-only">{v.lines}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-2 py-2 font-medium">{t.common.text}</th>
						<th scope="col" class="amount w-24 px-2 py-2 font-medium">{v.quantity}</th>
						<th scope="col" class="w-20 px-2 py-2 font-medium">{v.unit}</th>
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{v.price}</th>
						<th scope="col" class="amount w-20 px-2 py-2 font-medium">{v.discount}</th>
						<th scope="col" class="w-32 px-2 py-2 font-medium">{v.vat}</th>
						<th scope="col" class="amount w-32 px-2 py-2 font-medium">{v.sum}</th>
					</tr>
				</thead>
				<tbody>
					{#each invoice.lines as line, index (index)}
						<tr class="border-b align-top last:border-b-0">
							<td class="px-2 py-1.5">
								<span class="whitespace-pre-line">{line.text ?? ''}</span>
								{#if costOf(line)}
									<span class="block text-xs text-muted-foreground">{costOf(line)}</span>
								{/if}
							</td>
							<td class="amount px-2 py-1.5">
								{line.quantity
									? formatApi(line.quantity, { language: i18n.language, decimals: 0 })
									: ''}
							</td>
							<td class="px-2 py-1.5">{line.unit ?? ''}</td>
							<td class="amount px-2 py-1.5">{show(line.price)}</td>
							<td class="amount px-2 py-1.5">
								{line.discount
									? `${formatApi(line.discount, { language: i18n.language, decimals: 0 })} %`
									: ''}
							</td>
							<td class="px-2 py-1.5">{vatTitle(line.vat)}</td>
							<td class="amount px-2 py-1.5">{show(invoice.worked_out.amounts.lines[index])}</td>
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
				{#if settled.length === 0}
					<p class="text-muted-foreground">{v.notSettled}</p>
				{:else}
					<ul class="flex flex-col divide-y rounded-lg border">
						{#each settled as one (one.id)}
							<li class="flex flex-wrap items-center gap-3 px-3 py-1.5">
								<span class="font-mono">{one.date}</span>
								<span class="mr-auto">{t.payments.types[one.type]}</span>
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
				{#if mayIssue && open > 0n && !invoice.credit}
					<p class="mt-2">
						<button
							type="button"
							class="underline underline-offset-2"
							onclick={() => paying?.openWith(customer, [invoice.id], 'loss')}
						>
							{v.writeOff}
						</button>
					</p>
				{/if}
			</section>
			{#if house}
				<section aria-labelledby="house-work-title">
					<h2 id="house-work-title" class="mb-2 font-medium">
						{h.deduction} ({house.kind.toUpperCase()})
					</h2>
					{#if invoice.worked_out.amounts.house_work}
						{@const shares = invoice.worked_out.amounts.house_work.shares}
						<ul class="flex flex-col divide-y rounded-lg border">
							{#each house.buyers ?? [] as buyer, index (index)}
								<li class="flex flex-wrap items-center gap-3 px-3 py-1.5">
									<span>{buyer.name ?? ''}</span>
									<span class="mr-auto font-mono">{buyer.personal_number ?? ''}</span>
									<span class="amount">{show(shares[index])} {currency}</span>
								</li>
							{/each}
						</ul>
					{/if}
					{#if status}
						<dl class="mt-2 grid max-w-sm grid-cols-[1fr_auto] gap-x-6 gap-y-1">
							{#each ['deduction', 'credited', 'claimed', 'received', 'refused', 'open'] as const as name (name)}
								{#if name === 'open' || name === 'deduction' || status[name] !== '0.00'}
									<dt class="text-muted-foreground">{h.status[name]}</dt>
									<dd class="amount" data-testid="house-work-{name}">{show(status[name])}</dd>
								{/if}
							{/each}
						</dl>
						{#if mayIssue}
							<p class="mt-2 flex flex-wrap gap-4">
								<a
									class="underline underline-offset-2"
									href={resolve('/c/[company]/house-work', { company: companyId })}
								>
									{h.showClaims}
								</a>
								{#if status.received !== '0.00'}
									<button
										type="button"
										class="underline underline-offset-2"
										onclick={() => repaying?.repay(invoice)}
									>
										{h.payBack}
									</button>
								{/if}
							</p>
						{/if}
					{/if}
				</section>
			{/if}
			<InvoiceSendings
				{companyId}
				{invoice}
				onsend={(reminder: Reminder) => void sender?.send(invoice, reminder)}
				onmark={(reminder: Reminder) => marking?.ask(invoice, reminder)}
				{onchanged}
			/>
			{#if mayIssue && !invoice.existing}
				<p>
					<button
						type="button"
						class="underline underline-offset-2"
						onclick={() => marking?.ask(invoice)}
					>
						{v.sending.markInvoice}
					</button>
				</p>
			{/if}
			{#if invoice.credit_notes.length > 0}
				<section aria-labelledby="credits-title">
					<h2 id="credits-title" class="mb-2 font-medium">{v.creditNotes}</h2>
					<ul class="flex flex-col divide-y rounded-lg border">
						{#each invoice.credit_notes as note (note.id)}
							<li class="flex items-center gap-3 px-3 py-1.5">
								<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in href -->
								<a class="mr-auto underline" href={href(note.id)}>{note.number ?? v.creditDraft}</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
								<span class="amount">{show(note.total)} {currency}</span>
							</li>
						{/each}
					</ul>
				</section>
			{/if}
		</div>
		<div class="flex flex-col gap-3 rounded-lg border bg-card p-4">
			<InvoiceTotals
				amounts={invoice.worked_out.amounts}
				{currency}
				own={invoicing.currency}
				credit={invoice.credit}
			/>
			<dl class="flex justify-between border-t pt-2 text-sm font-medium">
				<dt>{v.list.open}</dt>
				<dd class="amount" data-testid="invoice-open">{show(invoice.open)} {currency}</dd>
			</dl>
		</div>
	</div>
</div>

<PaymentDialog bind:this={paying} {companyId} {invoicing} {series} onsaved={() => onchanged()} />
{#if mayIssue}
	<LetterSender bind:this={sender} {companyId} onsent={onchanged} />
	<SentDialog bind:this={marking} {companyId} onmarked={onchanged} />
	<ReminderDialog bind:this={reminding} {companyId} onmade={reminded} />
{/if}
<AgencyPaymentDialog bind:this={repaying} {companyId} {invoicing} onsaved={() => onchanged()} />
<UndoPaymentDialog bind:this={undoing} {companyId} onundone={onchanged} />
<ConfirmDialog
	bind:this={removing}
	title={(one: Invoice) => t.parties.removeTitle(one.number ?? '')}
	body={v.existing.removeBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={onchanged}
/>
