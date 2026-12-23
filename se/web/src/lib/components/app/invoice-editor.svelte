<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A draft of an invoice or a credit note. It can be saved however little is
written of it; what it lacks before it can be issued is listed. What it
comes to is asked of the server as it is written (calculateInvoice), so
that the form shows exactly what would be posted.
-->
<script lang="ts">
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import { onDestroy, tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { beforeNavigate, goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { choosable, type Invoicing } from '#lib/invoices/books.js';
	import {
		emptyInvoice,
		formField,
		formOf,
		toNewInvoice,
		usualVat,
		type InvoiceForm
	} from '#lib/invoices/form.js';
	import {
		listParties,
		partyChoice,
		readParty,
		type Choice,
		type Party
	} from '#lib/invoices/registers.js';
	import { formatApi } from '#lib/money.js';
	import { PdfOpener } from '#lib/reports/opener.svelte.js';
	import { pdfUrl } from '#lib/reports/pdf.js';
	import ConfirmDialog from './confirm-dialog.svelte';
	import DateField from './date-field.svelte';
	import HouseWorkFields from './house-work-fields.svelte';
	import InvoiceLines from './invoice-lines.svelte';
	import InvoiceTotals from './invoice-totals.svelte';
	import NativeSelect from './native-select.svelte';
	import PartyDialog from './party-dialog.svelte';
	import RegisterCombobox from './register-combobox.svelte';
	import TextField from './text-field.svelte';

	type Invoice = Schemas['Invoice'];

	let {
		companyId,
		invoicing,
		start,
		customer: startCustomer = '',
		credited,
		onsaved,
		onissued,
		onreload
	}: {
		companyId: string;
		invoicing: Invoicing;
		/** The draft, or null for a new one. It is read once. */
		start: Invoice | null;
		/** The customer of a new one, if it is known. */
		customer?: string;
		/** The invoice that this is a credit note of. */
		credited?: Invoice;
		onsaved: (invoice: Invoice) => void | Promise<void>;
		onissued: (invoice: Invoice) => void;
		/** Read the draft anew, when someone else has changed it. */
		onreload: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const mayIssue = $derived(company.can('invoices.issue'));

	let saved = $state.raw<Invoice | null>(untrack(() => start));
	let form = $state<InvoiceForm>(
		untrack(() => (start ? formOf(start, i18n.language) : emptyInvoice(startCustomer)))
	);
	const written = (): string => JSON.stringify(toNewInvoice(form).invoice);
	let kept = $state(untrack(written));
	const dirty = $derived(written() !== kept || toNewInvoice(form).problems.length > 0);

	/* --- The customer ------------------------------------------------- */

	let party = $state.raw<Party | null>(null);
	const chosen = $derived<Choice | null>(party ? partyChoice(party) : null);
	const taxed = $derived(party?.vat ?? 'domestic');
	const currency = $derived(
		form.currency.trim().toUpperCase() || party?.currency || invoicing.currency
	);
	let partyDialog = $state<{ openWith: (party: Party | null) => void }>();

	$effect(() => {
		const id = form.customer;
		untrack(() => {
			if (!id) party = null;
			else if (party?.id !== id)
				void readParty(companyId, 'customer', id).then(
					(read) => {
						if (form.customer !== id) return;
						party = read;
						taxLines();
					},
					() => {}
				);
		});
	});

	/** Lines that have no VAT yet get what goes with the customer. */
	function taxLines() {
		if (form.credits) return;
		for (const line of form.lines)
			if (line.vat === '') line.vat = usualVat([], invoicing.rules.sales, taxed);
	}

	/* --- What it comes to --------------------------------------------- */

	let worked = $state.raw<Schemas['InvoiceWorkedOut'] | null>(
		untrack(() => start?.worked_out ?? null)
	);
	let comesTo = $state.raw<ReadonlyMap<number, string>>(new Map());
	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));

	async function calculate() {
		const mine = ++asked;
		const { invoice, keys } = toNewInvoice(form);
		try {
			const read = await unwrap(
				api.POST('/companies/{company}/invoice-calculation', {
					params: { path: { company: companyId } },
					body: invoice
				})
			);
			if (mine !== asked) return;
			worked = {
				...read,
				hindrances: read.hindrances.map((one) => ({
					...one,
					field: one.field && formField(one.field, keys, form.buyers.length)
				}))
			};
			comesTo = new Map(read.amounts.lines.map((amount, index) => [keys[index], amount]));
		} catch {
			// While it is written it may not be readable; saving says why.
		}
	}

	let first = true;
	$effect(() => {
		void written();
		clearTimeout(timer);
		timer = setTimeout(() => void calculate(), first ? 0 : 300);
		first = false;
	});

	/* --- What is wrong ------------------------------------------------ */

	let problems = $state<{ field: string; message: string }[]>([]);
	let failure = $state('');
	let conflict = $state(false);
	const problem = (field: string) => problems.find((one) => one.field === field)?.message;
	const wrong = (field: string) => {
		const index = problems.findIndex((one) => one.field === field);
		return index < 0 ? undefined : `invoice-problem-${index}`;
	};
	const onLine = (field: string, message: string) => {
		const match = /^lines\[(\d+)\]/.exec(field);
		const row = match ? form.lines.findIndex((line) => line.key === Number(match[1])) + 1 : 0;
		return row > 0 ? t.vouchers.problemOnRow(row, message) : message;
	};

	async function show(found: { field: string; message: string }[]) {
		problems = found;
		await tick();
		const marked = document.querySelector<HTMLElement>('#invoice-form [aria-invalid="true"]');
		marked?.closest('details')?.setAttribute('open', '');
		(marked ?? document.getElementById('invoice-problems'))?.focus();
	}

	function oninput(event: Event) {
		if (!(event.target instanceof HTMLElement)) return;
		const field = event.target.dataset.field;
		if (field) problems = problems.filter((one) => one.field !== field);
		failure = '';
	}

	/* --- Saving, issuing, removing ------------------------------------ */

	let busy = $state(false);

	/** Saves the draft; whether it is as it is written here afterwards. */
	async function save(quietly = false): Promise<boolean> {
		if (busy) return false;
		failure = '';
		const { invoice, keys, problems: found } = toNewInvoice(form);
		if (found.length > 0) {
			await show(
				found.map((one) => ({
					field: one.field,
					message: one.code === 'days' ? i18n.error('payment-days.invalid') : v.notANumber
				}))
			);
			return false;
		}
		problems = [];
		busy = true;
		try {
			const sent = JSON.stringify(invoice);
			const answer = saved
				? await unwrap(
						api.PUT('/companies/{company}/invoices/{invoice}', {
							params: {
								path: { company: companyId, invoice: saved.id },
								header: { 'If-Match': `"${saved.etag}"` }
							},
							body: invoice
						})
					)
				: await unwrap(
						api.POST('/companies/{company}/invoices', {
							params: {
								path: { company: companyId },
								header: { 'Idempotency-Key': idempotencyKey() }
							},
							body: invoice
						})
					);
			saved = answer;
			kept = sent;
			if (!quietly) toast.success(v.savedDraft);
			await onsaved(answer);
			return true;
		} catch (error) {
			const said = describeFailure(error);
			conflict = said.conflict;
			if (said.field) {
				const field = formField(said.field, keys, form.buyers.length);
				await show([{ field, message: said.message }]);
			} else {
				failure = said.message;
				await tick();
				document.getElementById('invoice-problems')?.focus();
			}
			return false;
		} finally {
			busy = false;
		}
	}

	let issuing = $state<{ ask: (invoice: Invoice) => void }>();
	async function askIssue() {
		if (!(await save(true)) || !saved) return;
		if (saved.worked_out.hindrances.length > 0) {
			const { keys } = toNewInvoice(form);
			await show(
				saved.worked_out.hindrances.map((one) => ({
					field: formField(one.field ?? '', keys, form.buyers.length),
					message: i18n.error(one.code)
				}))
			);
			return;
		}
		issuing?.ask(saved);
	}

	async function issue(invoice: Invoice) {
		const issued = await unwrap(
			api.POST('/companies/{company}/invoices/{invoice}/issue', {
				params: {
					path: { company: companyId, invoice: invoice.id },
					header: { 'If-Match': `"${invoice.etag}"` }
				}
			})
		);
		const number = issued.number ?? '';
		const said = issued.worked_out.cash ? v.issuedCash : v.issued;
		toast.success(said(number, issued.credit));
		leaving = true;
		onissued(issued);
	}

	let removing = $state<{ ask: (invoice: Invoice) => void }>();
	async function remove(invoice: Invoice) {
		await unwrap(
			api.DELETE('/companies/{company}/invoices/{invoice}', {
				params: {
					path: { company: companyId, invoice: invoice.id },
					header: { 'If-Match': `"${invoice.etag}"` }
				}
			})
		);
		toast.success(v.removedDraft);
		leaving = true;
		await goto(resolve('/c/[company]/invoices', { company: companyId }));
	}

	const pdf = new PdfOpener();
	onDestroy(() => pdf.dispose());
	async function preview() {
		if ((!dirty && saved) || (await save(true)))
			if (saved) await pdf.open(pdfUrl(companyId, `/invoices/${saved.id}/pdf`));
	}

	/* --- Leaving with something that is not saved ---------------------- */

	let leaving = false;
	let left = $state<{ ask: (to: string) => void }>();
	beforeNavigate((navigation) => {
		if (leaving || !dirty) return;
		// The first saving of a new one only changes the address.
		if (saved && navigation.to?.params?.invoice === saved.id) return;
		navigation.cancel();
		// For another site or a closed tab the browser asks itself.
		if (!navigation.willUnload && navigation.to) left?.ask(navigation.to.url.href);
	});

	function onkeydown(event: KeyboardEvent) {
		if (event.key === 'Enter' && (event.ctrlKey || event.metaKey) && !event.isComposing) {
			event.preventDefault();
			void save();
		}
	}

	const selectable = $derived(
		choosable(
			invoicing.accounts,
			form.lines.map((line) => line.account)
		)
	);
	const settingsHref = $derived(resolve('/c/[company]/settings/invoices', { company: companyId }));
	const remarks = $derived(worked?.remarks ?? []);
	const remarkText = (code: string) =>
		({ ...v.remarks, ...t.houseWork.remarks })[code as keyof typeof v.remarks] ?? code;
</script>

{#snippet field(
	name:
		| 'payment_days'
		| 'currency'
		| 'rate'
		| 'your_reference'
		| 'our_reference'
		| 'order'
		| 'exempt_note'
		| 'credits_text',
	label: string,
	more: Record<string, unknown> = {}
)}
	<TextField
		id="invoice-{name}"
		{label}
		problem={problem(name)}
		data-field={name}
		value={form[name]}
		oninput={(event: { currentTarget: HTMLInputElement }) =>
			(form[name] = event.currentTarget.value)}
		{...more}
	/>
{/snippet}

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center gap-2">
		<h1 class="mr-auto text-xl font-semibold">
			{form.credit
				? credited?.number
					? v.creditOf(credited.number)
					: v.creditDraft
				: saved
					? v.draftTitle
					: v.newTitle}
		</h1>
		<Button
			type="button"
			variant="outline"
			disabled={busy || pdf.making || company.server?.pdf === false}
			onclick={preview}
		>
			<FileTextIcon aria-hidden="true" />
			{pdf.making ? t.mail.pdfMaking : v.preview}
		</Button>
		{#if saved}
			<Button type="button" variant="outline" onclick={() => saved && removing?.ask(saved)}>
				{v.removeDraft}
			</Button>
		{/if}
		<Button type="submit" form="invoice-form" variant="outline" disabled={busy}>
			{v.saveDraft}
		</Button>
		{#if mayIssue}
			<Button type="button" disabled={busy} onclick={askIssue}>{v.issue}</Button>
		{/if}
	</div>
	{#if pdf.failure}
		<Alert.Root variant="destructive">
			<Alert.Description>{pdf.failure}</Alert.Description>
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

	<!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
	<form
		id="invoice-form"
		class="flex flex-col gap-4"
		novalidate
		onsubmit={(event) => {
			event.preventDefault();
			void save();
		}}
		{onkeydown}
		{oninput}
		onchange={oninput}
	>
		{#if problems.length > 0 || failure}
			<div id="invoice-problems" tabindex="-1">
				<Alert.Root variant="destructive" role="alert">
					<Alert.Title>{v.problemsTitle}</Alert.Title>
					<Alert.Description>
						{#if failure}
							<p>{failure}</p>
							{#if conflict}
								<Button type="button" variant="outline" size="sm" onclick={onreload}>
									{v.readAgain}
								</Button>
							{/if}
						{/if}
						<ul class="list-inside list-disc">
							{#each problems as one, index (index)}
								<li id="invoice-problem-{index}">
									{onLine(one.field, one.message)}
									{#if one.field.startsWith('settings')}
										<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved above -->
										<a class="underline" href={settingsHref}>{t.invoiceSettings.title}</a>
										<!-- eslint-enable svelte/no-navigation-without-resolve -->
									{/if}
								</li>
							{/each}
						</ul>
					</Alert.Description>
				</Alert.Root>
			</div>
		{/if}

		<div class="grid items-start gap-4 lg:grid-cols-[3fr_2fr]">
			<div class="flex flex-col gap-1.5">
				<Label id="invoice-party-label" for="invoice-party">{v.customer} *</Label>
				<div class="flex gap-2">
					<RegisterCombobox
						id="invoice-party"
						labelledby="invoice-party-label"
						describedby={wrong('customer')}
						emptyText={t.parties.noMatch}
						invalid={problem('customer') !== undefined}
						disabled={form.credits !== ''}
						data-field="customer"
						{chosen}
						bind:value={form.customer}
						search={async (text: string) =>
							(await listParties(companyId, 'customer', { text, limit: 30 })).items.map(
								partyChoice
							)}
					/>
					{#if !form.credits}
						<Button type="button" variant="outline" onclick={() => partyDialog?.openWith(null)}>
							<PlusIcon aria-hidden="true" />
							{t.parties.customer.add}
						</Button>
					{/if}
				</div>
				{#if party}
					<p class="text-xs text-muted-foreground">
						{[party.address.street, party.address.postal_code, party.address.city]
							.filter(Boolean)
							.join(', ')}
						{#if party.vat !== 'domestic'}· {t.parties.vatWays[party.vat]}{/if}
						<button
							type="button"
							class="ml-1 underline underline-offset-2"
							onclick={() => partyDialog?.openWith(party)}
						>
							{v.changeCustomer}
						</button>
					</p>
				{/if}
			</div>
			<div class="grid grid-cols-2 gap-4">
				<DateField
					id="invoice-date"
					label={v.date}
					placeholder={worked?.date ?? today()}
					help={v.dateHelp}
					problem={problem('date')}
					data-field="date"
					bind:value={form.date}
				/>
				{#if form.credit}
					{@render field('order', v.order, { maxlength: 200 })}
				{:else}
					<DateField
						id="invoice-due"
						label={v.due}
						base={form.date || today()}
						placeholder={worked?.due ?? ''}
						help={v.dueHelp}
						problem={problem('due')}
						data-field="due"
						bind:value={form.due}
					/>
				{/if}
			</div>
		</div>

		{#if !form.credit && (party?.person || form.house_work)}
			<HouseWorkFields bind:form {party} {problem} />
		{/if}

		<InvoiceLines
			{companyId}
			{invoicing}
			{selectable}
			{taxed}
			credited={form.credits ? (credited?.lines ?? []) : undefined}
			houseWork={form.credit ? '' : form.house_work}
			{comesTo}
			{wrong}
			onchanged={() => (problems = [])}
			bind:lines={form.lines}
		/>

		<div class="grid items-start gap-6 lg:grid-cols-[3fr_2fr]">
			<div class="flex flex-col gap-4">
				<div class="flex flex-col gap-1.5">
					<Label for="invoice-text">{v.text}</Label>
					<Textarea
						id="invoice-text"
						rows={2}
						maxlength={2000}
						aria-describedby="invoice-text-help"
						data-field="text"
						bind:value={form.text}
					/>
					<p id="invoice-text-help" class="text-xs text-muted-foreground">{v.textHelp}</p>
				</div>
				<details class="rounded-lg border px-3 py-2">
					<summary class="cursor-pointer text-sm font-medium">{v.more}</summary>
					<div class="grid gap-4 py-3 sm:grid-cols-2">
						{@render field('your_reference', v.yourReference, {
							maxlength: 200,
							placeholder: party?.contact
						})}
						{@render field('our_reference', v.ourReference, { maxlength: 200 })}
						{#if !form.credit}
							{@render field('order', v.order, { maxlength: 200 })}
							{@render field('payment_days', t.parties.paymentDays, {
								maxlength: 3,
								inputmode: 'numeric',
								placeholder: String(party?.payment_days ?? invoicing.settings.payment_days)
							})}
						{/if}
						<DateField
							id="invoice-delivered_from"
							label={v.deliveredFrom}
							base={form.date || today()}
							problem={problem('delivered_from')}
							data-field="delivered_from"
							bind:value={form.delivered_from}
						/>
						<DateField
							id="invoice-delivered"
							label={v.delivered}
							help={v.deliveredHelp}
							base={form.date || today()}
							problem={problem('delivered')}
							data-field="delivered"
							bind:value={form.delivered}
						/>
						<div class="flex flex-col gap-1.5">
							<Label for="invoice-language">{v.language}</Label>
							<NativeSelect id="invoice-language" bind:value={form.language}>
								<option value="">{v.asCustomer}</option>
								<option value="sv">{t.parties.languages.sv}</option>
								<option value="en">{t.parties.languages.en}</option>
							</NativeSelect>
						</div>
						{#if form.credit && !form.credits}
							{@render field('credits_text', v.creditsText, { maxlength: 200 })}
						{/if}
						{#if !form.credits}
							{@render field('currency', t.parties.currency, {
								maxlength: 3,
								placeholder: party?.currency ?? invoicing.currency,
								inputClass: 'font-mono uppercase'
							})}
							{@render field('exempt_note', v.exemptNote, {
								maxlength: 500,
								help: v.exemptNoteHelp,
								class: 'sm:col-span-2'
							})}
							{#if party?.person || form.prices_with_vat}
								<label class="flex items-center gap-2 text-sm sm:col-span-2">
									<input
										type="checkbox"
										class="size-4"
										data-field="prices_with_vat"
										bind:checked={form.prices_with_vat}
									/>
									{v.pricesWithVat}
								</label>
							{/if}
						{/if}
					</div>
				</details>
				{#if currency !== invoicing.currency && !form.credits}
					{@render field('rate', v.rate(currency, invoicing.currency), {
						inputmode: 'decimal',
						inputClass: 'amount max-w-40',
						help: v.rateHelp
					})}
				{/if}
			</div>
			<div class="flex flex-col gap-4 rounded-lg border bg-card p-4">
				{#if worked}
					<InvoiceTotals
						amounts={worked.amounts}
						currency={worked.currency ?? currency}
						own={invoicing.currency}
						credit={form.credit}
					/>
				{/if}
				{#if remarks.length > 0}
					<ul class="flex flex-col gap-1 border-t pt-3 text-sm" aria-label={v.remarksTitle}>
						{#each remarks as remark (remark)}
							<li>{remarkText(remark)}</li>
						{/each}
					</ul>
				{/if}
				{#if worked && worked.hindrances.length > 0}
					<div class="border-t pt-3 text-sm text-muted-foreground">
						<p class="font-medium">{v.before}</p>
						<ul class="list-inside list-disc">
							{#each worked.hindrances as one, index (index)}
								<li>{onLine(one.field ?? '', i18n.error(one.code))}</li>
							{/each}
						</ul>
					</div>
				{/if}
			</div>
		</div>
	</form>
</div>

<PartyDialog
	bind:this={partyDialog}
	{companyId}
	kind="customer"
	accounts={invoicing.accounts}
	onsaved={(changed: Party) => {
		party = changed;
		form.customer = changed.id;
		taxLines();
		// What it says is of the customer: reckoned again with the new terms.
		void calculate();
	}}
/>

<ConfirmDialog
	bind:this={issuing}
	title={() => (form.credit ? v.issueCreditTitle : v.issueTitle)}
	body={worked?.cash
		? form.credit
			? v.issueCreditCashBody
			: v.issueCashBody
		: form.credit
			? v.issueCreditBody
			: v.issueBody}
	action={v.issue}
	confirmed={issue}
	onconflict={onreload}
>
	{#snippet children(invoice: Invoice)}
		<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
			<dt class="text-muted-foreground">{v.customer}</dt>
			<dd>{party?.name ?? ''}</dd>
			<dt class="text-muted-foreground">{v.date}</dt>
			<dd class="font-mono">{invoice.worked_out.date ?? ''}</dd>
			{#if invoice.worked_out.due && !invoice.credit}
				<dt class="text-muted-foreground">{v.due}</dt>
				<dd class="font-mono">{invoice.worked_out.due}</dd>
			{/if}
			<dt class="text-muted-foreground">{v.total}</dt>
			<dd>
				{formatApi(
					invoice.worked_out.amounts.house_work?.to_pay ?? invoice.worked_out.amounts.total,
					{ language: i18n.language }
				)}
				{invoice.worked_out.currency ?? ''}
			</dd>
		</dl>
	{/snippet}
</ConfirmDialog>

<ConfirmDialog
	bind:this={removing}
	title={() => v.removeDraftTitle}
	body={v.removeDraftBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={onreload}
/>

<ConfirmDialog
	bind:this={left}
	title={() => v.leaveTitle}
	body={v.leaveBody}
	action={v.leave}
	destructive
	confirmed={async (to: string) => {
		leaving = true;
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- where the user was going
		await goto(to);
	}}
/>
