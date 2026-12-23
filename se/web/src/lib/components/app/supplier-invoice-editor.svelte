<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice from a supplier, entered from its paper. There are no drafts:
it is entered in one go, with a preliminary voucher, and can be corrected
until that is posted. Enter goes to the next field, Ctrl+Enter enters it. How it would be posted is asked of the server while
it is written (calculateSupplierInvoice).
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { onDestroy, tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { beforeNavigate, goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { choosable, type Invoicing } from '#lib/invoices/books.js';
	import { formField } from '#lib/invoices/form.js';
	import {
		listParties,
		partyChoice,
		readParty,
		type Choice,
		type Party
	} from '#lib/invoices/registers.js';
	import {
		billOf,
		emptyBill,
		emptyBillLine,
		isBlankBillLine,
		payTo,
		toNewBill,
		usualPurchaseVat,
		type BillForm,
		type BillLineForm
	} from '#lib/invoices/supplier-invoice.js';
	import { formatApi } from '#lib/money.js';
	import AccountCombobox from './account-combobox.svelte';
	import ConfirmDialog from './confirm-dialog.svelte';
	import DateField from './date-field.svelte';
	import NativeSelect from './native-select.svelte';
	import PartyDialog from './party-dialog.svelte';
	import RegisterCombobox from './register-combobox.svelte';
	import TextField from './text-field.svelte';

	type Bill = Schemas['SupplierInvoice'];

	let {
		companyId,
		invoicing,
		start = null,
		supplier: startSupplier = '',
		documents = [],
		heading,
		onsaved,
		onreload
	}: {
		companyId: string;
		invoicing: Invoicing;
		/** The one that is corrected, or null for a new one. Read once. */
		start?: Bill | null;
		/** The supplier of a new one, if it is known. */
		supplier?: string;
		/** The ids of the documents that a new one is entered from. */
		documents?: readonly string[];
		heading: string;
		onsaved: (bill: Bill) => void | Promise<void>;
		/** Read the one that is corrected anew: someone else changed it. */
		onreload?: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const s = $derived(t.supplierInvoices);

	let form = $state<BillForm>(
		untrack(() => (start ? billOf(start, i18n.language) : emptyBill(startSupplier)))
	);
	const written = (): string => JSON.stringify(toNewBill(form).bill);
	let kept = $state(untrack(written));
	const dirty = $derived(written() !== kept || toNewBill(form).problems.length > 0);

	/* --- The supplier --------------------------------------------------- */

	let party = $state.raw<Party | null>(null);
	const chosen = $derived<Choice | null>(party ? partyChoice(party) : null);
	const taxed = $derived(party?.vat ?? 'domestic');
	const currency = $derived(
		form.currency.trim().toUpperCase() || party?.currency || invoicing.currency
	);
	const purchases = $derived(invoicing.rules.purchases);
	let partyDialog = $state<{ openWith: (party: Party | null) => void }>();
	/** The other invoices of the supplier, for a credit note. */
	let others = $state.raw<Schemas['SupplierInvoiceRow'][]>([]);

	$effect(() => {
		const id = form.supplier;
		untrack(() => {
			others = [];
			if (!id) party = null;
			else {
				if (party?.id !== id)
					void readParty(companyId, 'supplier', id).then(
						(read) => {
							if (form.supplier === id) party = read;
						},
						() => {}
					);
				void asLastTime(id);
			}
		});
	});

	/** The account and the VAT of the latest invoice of the supplier, on a
	 *  new one that nothing is written on yet: they are often the same. */
	async function asLastTime(id: string) {
		try {
			const path = { company: companyId };
			const { items } = await unwrap(
				api.GET('/companies/{company}/supplier-invoices', {
					params: { path, query: { supplier: id, limit: 50 } }
				})
			);
			if (form.supplier !== id) return;
			others = items.filter((row) => !row.credit && !row.voided && row.id !== start?.id);
			const latest = items.find((row) => !row.existing && !row.voided);
			if (start || !latest || !form.lines.every(isBlankBillLine)) return taxLines();
			const before = await unwrap(
				api.GET('/companies/{company}/supplier-invoices/{invoice}', {
					params: { path: { ...path, invoice: latest.id } }
				})
			);
			if (form.supplier !== id || !form.lines.every(isBlankBillLine)) return;
			const [line] = before.lines;
			if (line)
				form.lines = [{ ...emptyBillLine(), account: line.account ?? '', vat: line.vat ?? '' }];
		} catch {
			// It is only a suggestion.
		}
		taxLines();
	}

	function taxLines() {
		for (const line of form.lines)
			if (line.vat === '') line.vat = usualPurchaseVat([], purchases, taxed);
	}
	$effect(() => {
		if (party) untrack(taxLines);
	});

	/* --- How it would be posted ----------------------------------------- */

	let worked = $state.raw<Schemas['SupplierInvoiceWorkedOut'] | null>(null);
	let keysSent = $state.raw<number[]>([]);
	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));

	async function calculate() {
		const mine = ++asked;
		const { bill, keys, problems: unread } = toNewBill(form);
		if (unread.length > 0) return;
		try {
			const read = await unwrap(
				api.POST('/companies/{company}/supplier-invoice-calculation', {
					params: {
						path: { company: companyId },
						query: start ? { replaces: start.id } : {}
					},
					body: bill
				})
			);
			if (mine !== asked) return;
			worked = read;
			keysSent = keys;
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
	const comesTo = (line: BillLineForm) => worked?.amounts.lines[keysSent.indexOf(line.key)];

	/* --- What is wrong -------------------------------------------------- */

	let problems = $state<{ field: string; message: string }[]>([]);
	let failure = $state('');
	let conflict = $state(false);
	const problem = (field: string) => problems.find((one) => one.field === field)?.message;
	const wrong = (field: string) => {
		const index = problems.findIndex((one) => one.field === field);
		return index < 0 ? undefined : `bill-problem-${index}`;
	};
	const onLine = (field: string, message: string) => {
		const match = /^lines\[(\d+)\]/.exec(field);
		const row = match ? form.lines.findIndex((line) => line.key === Number(match[1])) + 1 : 0;
		return row > 0 ? t.vouchers.problemOnRow(row, message) : message;
	};

	async function show(found: { field: string; message: string }[]) {
		problems = found;
		await tick();
		const marked = document.querySelector<HTMLElement>('#bill-form [aria-invalid="true"]');
		marked?.closest('details')?.setAttribute('open', '');
		(marked ?? document.getElementById('bill-problems'))?.focus();
	}

	function oninput(event: Event) {
		if (!(event.target instanceof HTMLElement)) return;
		const field = event.target.dataset.field;
		if (field) problems = problems.filter((one) => one.field !== field);
		failure = '';
	}

	/* --- Entering it ---------------------------------------------------- */

	let busy = $state(false);
	/** The same for every try to enter the same thing. */
	let key = '';
	let tried = '';

	async function save() {
		if (busy) return;
		failure = '';
		conflict = false;
		const { bill, keys, problems: unread } = toNewBill(form);
		if (unread.length > 0) return show(unread.map((field) => ({ field, message: v.notANumber })));
		problems = [];
		busy = true;
		const sent = JSON.stringify([bill, documents]);
		if (sent !== tried) {
			tried = sent;
			key = idempotencyKey();
		}
		try {
			const path = { company: companyId };
			const saved = start
				? await unwrap(
						api.POST('/companies/{company}/supplier-invoices/{invoice}/replacement', {
							params: {
								path: { ...path, invoice: start.id },
								header: { 'If-Match': `"${start.etag}"` }
							},
							body: bill
						})
					)
				: await unwrap(
						api.POST('/companies/{company}/supplier-invoices', {
							params: { path, header: { 'Idempotency-Key': key } },
							body: { ...bill, documents: documents.length > 0 ? [...documents] : undefined }
						})
					);
			tried = '';
			toast.success(start ? s.corrected : s.entered(saved.serial));
			// The next one, if the form stays where it is.
			form = emptyBill();
			kept = written();
			worked = null;
			await onsaved(saved);
			await tick();
			document.getElementById('bill-supplier')?.focus();
		} catch (error) {
			const said = describeFailure(error);
			conflict = said.conflict;
			if (said.field) await show([{ field: formField(said.field, keys), message: said.message }]);
			else {
				failure = said.message;
				await tick();
				document.getElementById('bill-problems')?.focus();
			}
		} finally {
			busy = false;
		}
	}

	async function addLine() {
		const line = { ...emptyBillLine(), vat: usualPurchaseVat(form.lines, purchases, taxed) };
		form.lines.push(line);
		problems = [];
		await tick();
		document.getElementById(`bill-account-${line.key}`)?.focus();
	}
	async function removeLine(index: number) {
		form.lines.splice(index, 1);
		if (form.lines.length === 0)
			form.lines.push({ ...emptyBillLine(), vat: usualPurchaseVat([], purchases, taxed) });
		problems = [];
		await tick();
		const near = form.lines[Math.min(index, form.lines.length - 1)];
		document.getElementById(`bill-account-${near.key}`)?.focus();
	}

	/* --- Leaving with something that is not saved ----------------------- */

	let leaving = false;
	let left = $state<{ ask: (to: string) => void }>();
	beforeNavigate((navigation) => {
		if (leaving || busy || !dirty) return;
		navigation.cancel();
		if (!navigation.willUnload && navigation.to) left?.ask(navigation.to.url.href);
	});

	/* As for a voucher: Enter goes to the next field, and from the last one to
	 * the button. What is entered is in the books at once, so it takes the
	 * button, or Ctrl+Enter, to do it. */
	async function onkeydown(event: KeyboardEvent) {
		if (event.key !== 'Enter' || event.isComposing) return;
		const entry = event.currentTarget;
		if (event.ctrlKey || event.metaKey) {
			event.preventDefault();
			return void save();
		}
		const target = event.target;
		if (!(entry instanceof HTMLElement) || !(target instanceof HTMLElement)) return;
		if (target.dataset.field === undefined) return;
		event.preventDefault();
		await tick();
		const fields = [...entry.querySelectorAll<HTMLElement>('[data-field]')].filter((one) =>
			one.checkVisibility()
		);
		const next =
			fields[fields.indexOf(target) + 1] ??
			entry.querySelector<HTMLElement>('button[type="submit"]');
		next?.focus();
		if (next instanceof HTMLInputElement) next.select();
	}

	const selectable = $derived(
		choosable(
			invoicing.accounts,
			form.lines.map((line) => line.account)
		)
	);
	const ways = $derived(
		(['domestic', 'construction', 'eu', 'import'] as const).map((group) => ({
			group,
			purchases: purchases.filter((purchase) => purchase.taxed === group)
		}))
	);
	const show2 = (text: string | undefined) =>
		text ? formatApi(text, { language: i18n.language }) : '';
	const accountOf = (line: Schemas['PaymentLine']) => `${line.number} ${line.name}`.trim();
	const settingsHref = $derived(resolve('/c/[company]/settings/invoices', { company: companyId }));
</script>

{#snippet field(
	name: 'number' | 'reference' | 'total' | 'currency' | 'rate' | 'note',
	label: string,
	more: Record<string, unknown> = {}
)}
	<TextField
		id="bill-{name}"
		{label}
		problem={problem(name)}
		data-field={name}
		value={form[name]}
		oninput={(event: { currentTarget: HTMLInputElement }) =>
			(form[name] = event.currentTarget.value)}
		{...more}
	/>
{/snippet}

{#snippet amount(line: BillLineForm, name: 'amount' | 'vat_amount', placeholder: string)}
	{@const at = `lines[${line.key}].${name}`}
	<Input
		id="bill-{name}-{line.key}"
		class="amount"
		inputmode="decimal"
		autocomplete="off"
		{placeholder}
		aria-labelledby="bill-col-{name} bill-row-{line.key}"
		aria-invalid={wrong(at) ? 'true' : undefined}
		aria-describedby={wrong(at)}
		data-field={at}
		bind:value={line[name]}
	/>
{/snippet}

<!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
<form
	id="bill-form"
	class="flex min-w-0 flex-col gap-4"
	aria-label={heading}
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
		<div id="bill-problems" tabindex="-1">
			<Alert.Root variant="destructive" role="alert">
				<Alert.Title>{s.problemsTitle}</Alert.Title>
				<Alert.Description>
					{#if failure}
						<p>{failure}</p>
						{#if conflict && onreload}
							<Button type="button" variant="outline" size="sm" onclick={onreload}>
								{v.readAgain}
							</Button>
						{/if}
					{/if}
					<ul class="list-inside list-disc">
						{#each problems as one, index (index)}
							<li id="bill-problem-{index}">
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

	<div class="flex flex-col gap-1.5">
		<Label id="bill-supplier-label" for="bill-supplier">{s.supplier} *</Label>
		<div class="flex gap-2">
			<RegisterCombobox
				id="bill-supplier"
				labelledby="bill-supplier-label"
				describedby={wrong('supplier')}
				emptyText={t.parties.noMatch}
				invalid={problem('supplier') !== undefined}
				data-field="supplier"
				{chosen}
				bind:value={form.supplier}
				search={async (text: string) =>
					(await listParties(companyId, 'supplier', { text, limit: 30 })).items.map(partyChoice)}
			/>
			<Button type="button" variant="outline" onclick={() => partyDialog?.openWith(null)}>
				<PlusIcon aria-hidden="true" />
				{t.parties.supplier.add}
			</Button>
		</div>
		{#if party}
			<p class="text-xs text-muted-foreground">
				{payTo(party.pay_to) || s.noPayTo}
				{#if party.vat !== 'domestic'}· {t.parties.vatWays[party.vat]}{/if}
				<button
					type="button"
					class="ml-1 underline underline-offset-2"
					onclick={() => partyDialog?.openWith(party)}
				>
					{s.changeSupplier}
				</button>
			</p>
		{/if}
	</div>

	<div class="grid gap-4 sm:grid-cols-3">
		{@render field('number', `${v.number} *`, { maxlength: 40, inputClass: 'font-mono' })}
		<DateField
			id="bill-date"
			label="{v.date} *"
			problem={problem('date')}
			data-field="date"
			bind:value={form.date}
		/>
		{#if !form.credit}
			<DateField
				id="bill-due"
				label={v.due}
				base={form.date || today()}
				placeholder={worked?.due ?? ''}
				help={v.dueHelp}
				problem={problem('due')}
				data-field="due"
				bind:value={form.due}
			/>
		{/if}
		{@render field('total', `${s.total(currency)} *`, {
			inputmode: 'decimal',
			inputClass: 'amount',
			help: s.totalHelp
		})}
		{@render field('reference', v.reference, { maxlength: 40, inputClass: 'font-mono' })}
		{#if currency !== invoicing.currency}
			{@render field('rate', v.rate(currency, invoicing.currency), {
				inputmode: 'decimal',
				inputClass: 'amount',
				help: v.rateHelp
			})}
		{/if}
	</div>

	<div class="flex flex-wrap items-end gap-4">
		<label class="flex h-8 items-center gap-2 text-sm">
			<input type="checkbox" class="size-4" bind:checked={form.credit} />
			{v.existing.credit}
		</label>
		{#if form.credit}
			<div class="flex min-w-48 flex-col gap-1.5">
				<Label for="bill-credits">{v.creditsInvoice}</Label>
				<NativeSelect
					id="bill-credits"
					data-field="credits"
					aria-invalid={problem('credits') ? 'true' : undefined}
					bind:value={form.credits}
				>
					<option value="">{s.creditsNone}</option>
					{#each others as row (row.id)}
						<option value={row.id}>{row.number} · {row.date} · {show2(row.total)}</option>
					{/each}
				</NativeSelect>
			</div>
		{/if}
	</div>

	<div class="relative overflow-x-auto rounded-lg border">
		<table class="w-full min-w-[42rem] table-fixed text-sm">
			<caption class="sr-only">{s.lines}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="w-9 px-2 py-2 font-medium">{t.templates.row}</th>
					<th scope="col" id="bill-col-account" class="w-28 px-2 py-2 font-medium">
						{t.common.account}
					</th>
					<th scope="col" id="bill-col-text" class="px-2 py-2 font-medium">{t.common.text}</th>
					<th scope="col" id="bill-col-amount" class="amount w-32 px-2 py-2 font-medium">
						{s.net}
					</th>
					<th scope="col" id="bill-col-vat" class="w-32 px-2 py-2 font-medium">{v.vat}</th>
					<th scope="col" id="bill-col-vat_amount" class="amount w-28 px-2 py-2 font-medium">
						{s.vatAmount}
					</th>
					<th scope="col" class="w-10 px-2 py-2">
						<span class="sr-only">{t.accounts.actions}</span>
					</th>
				</tr>
			</thead>
			<tbody>
				{#each form.lines as line, row (line.key)}
					{@const at = `lines[${line.key}]`}
					<tr class="border-b align-top last:border-b-0">
						<th
							scope="row"
							id="bill-row-{line.key}"
							class="px-2 pt-2.5 font-normal text-muted-foreground"
						>
							<span class="sr-only">{t.templates.row}</span>
							{row + 1}
						</th>
						<td class="p-1">
							<AccountCombobox
								id="bill-account-{line.key}"
								accounts={selectable}
								emptyText={t.vouchers.noAccount}
								labelledby="bill-col-account bill-row-{line.key}"
								describedby={wrong(`${at}.account`)}
								invalid={wrong(`${at}.account`) !== undefined}
								data-field="{at}.account"
								bind:value={line.account}
							/>
						</td>
						<td class="p-1">
							<Input
								id="bill-text-{line.key}"
								maxlength={200}
								autocomplete="off"
								aria-labelledby="bill-col-text bill-row-{line.key}"
								data-field="{at}.text"
								bind:value={line.text}
							/>
						</td>
						<td class="p-1">{@render amount(line, 'amount', show2(comesTo(line)?.net))}</td>
						<td class="p-1">
							<NativeSelect
								id="bill-vat-{line.key}"
								aria-labelledby="bill-col-vat bill-row-{line.key}"
								aria-invalid={wrong(`${at}.vat`) ? 'true' : undefined}
								aria-describedby={wrong(`${at}.vat`)}
								data-field="{at}.vat"
								bind:value={line.vat}
							>
								<option value="">–</option>
								{#each ways as way (way.group)}
									<optgroup label={t.parties.vatWays[way.group]}>
										{#each way.purchases as purchase (purchase.code)}
											<option value={purchase.code}>{purchase.title}</option>
										{/each}
									</optgroup>
								{/each}
							</NativeSelect>
						</td>
						<td class="p-1">{@render amount(line, 'vat_amount', show2(comesTo(line)?.vat))}</td>
						<td class="p-1">
							<Button
								type="button"
								variant="ghost"
								size="icon-sm"
								aria-label={t.templates.removeLine(row + 1)}
								onclick={() => removeLine(row)}
							>
								<XIcon aria-hidden="true" />
							</Button>
						</td>
					</tr>
				{/each}
			</tbody>
		</table>
	</div>
	<div class="flex flex-wrap items-center gap-x-4 gap-y-2">
		<Button type="button" variant="outline" onclick={addLine}>
			<PlusIcon aria-hidden="true" />
			{t.templates.addLine}
		</Button>
		<p class="min-w-48 flex-1 text-xs text-muted-foreground">{s.linesHelp}</p>
	</div>

	<details class="rounded-lg border px-3 py-2">
		<summary class="cursor-pointer text-sm font-medium">{s.more}</summary>
		<div class="grid gap-4 py-3 sm:grid-cols-2">
			<DateField
				id="bill-booked"
				label={s.booked}
				base={form.date || today()}
				placeholder={worked?.booked ?? ''}
				help={s.bookedHelp}
				problem={problem('booked')}
				data-field="booked"
				bind:value={form.booked}
			/>
			{@render field('currency', t.parties.currency, {
				maxlength: 3,
				placeholder: party?.currency ?? invoicing.currency,
				inputClass: 'font-mono uppercase'
			})}
			{@render field('note', t.payments.note, { maxlength: 500, class: 'sm:col-span-2' })}
		</div>
	</details>

	<div class="flex flex-col gap-3 rounded-lg border bg-card p-4 text-sm" aria-live="polite">
		{#if worked && worked.posting.length > 0}
			<table class="w-full">
				<caption class="pb-1 text-left text-xs font-medium text-muted-foreground">
					{worked.cash
						? t.cashMethod.whenPaid
						: `${t.payments.posted}${worked.booked ? ` ${worked.booked}` : ''}`}
				</caption>
				<tbody>
					{#each worked.posting as line, index (index)}
						<tr>
							<td class="py-0.5">{accountOf(line)}</td>
							<td class="amount w-32 py-0.5">
								{line.amount.startsWith('-') ? '' : show2(line.amount)}
							</td>
							<td class="amount w-32 py-0.5">
								{line.amount.startsWith('-') ? show2(line.amount.slice(1)) : ''}
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		{/if}
		{#if worked && worked.remarks.length > 0}
			<ul class="flex flex-col gap-1" aria-label={v.remarksTitle}>
				{#each worked.remarks as remark (remark)}
					<li>{s.remarks[remark as keyof typeof s.remarks] ?? remark}</li>
				{/each}
			</ul>
		{/if}
		{#if worked && worked.hindrances.length > 0}
			<div class="text-muted-foreground">
				<p class="font-medium">{s.before}</p>
				<ul class="list-inside list-disc">
					{#each worked.hindrances as one, index (index)}
						<li>{onLine(formField(one.field ?? '', keysSent), i18n.error(one.code))}</li>
					{/each}
				</ul>
			</div>
		{/if}
	</div>
	<div>
		<Button type="submit" disabled={busy}>{start ? s.saveCorrection : s.enter}</Button>
	</div>
</form>

<PartyDialog
	bind:this={partyDialog}
	{companyId}
	kind="supplier"
	accounts={invoicing.accounts}
	onsaved={(changed: Party) => {
		party = changed;
		form.supplier = changed.id;
		void calculate();
	}}
/>

<ConfirmDialog
	bind:this={left}
	title={() => v.leaveTitle}
	body={s.leaveBody}
	action={v.leave}
	destructive
	confirmed={async (to: string) => {
		leaving = true;
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- where the user was going
		await goto(to);
	}}
/>
