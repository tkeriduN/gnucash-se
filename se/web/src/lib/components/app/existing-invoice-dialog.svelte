<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An invoice that another program issued, or that was posted there, and that
is not paid: it is in the opening balances and is not posted, but can then
be paid here.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		listParties,
		partyChoice,
		type Choice,
		type PartyKind
	} from '#lib/invoices/registers.js';
	import { parseAmount, toApi } from '#lib/money.js';
	import DateField from './date-field.svelte';
	import RegisterCombobox from './register-combobox.svelte';
	import TextField from './text-field.svelte';

	let {
		companyId,
		currency,
		kind = 'customer',
		onsaved
	}: {
		companyId: string;
		kind?: PartyKind;
		/** The company's own. */
		currency: string;
		onsaved: (invoice: Schemas['Invoice'] | Schemas['SupplierInvoice']) => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const e = $derived(v.existing);

	const empty = {
		party: '',
		credit: false,
		number: '',
		date: '',
		due: '',
		reference: '',
		currency: '',
		total: '',
		open: '',
		value: ''
	};
	let open = $state(false);
	let form = $state({ ...empty });
	let chosen = $state<Choice | null>(null);
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);
	const foreign = $derived(
		form.currency.trim() !== '' && form.currency.trim().toUpperCase() !== currency
	);

	export function openWith() {
		// Several are often entered in a row: the customer or supplier stays.
		form = { ...empty, party: form.party };
		wrong = { field: '', message: '' };
		failure = '';
		open = true;
	}

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);

	async function show(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#existing-form [aria-invalid="true"]');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (saving) return;
		failure = '';
		if (!form.party)
			return show(
				kind,
				i18n.error(
					kind === 'customer' ? 'invoice.customer-missing' : 'supplier-invoice.supplier-missing'
				)
			);
		if (!form.number.trim()) return show('number', i18n.error('invoice.number-missing'));
		if (!form.date) return show('date', i18n.error('date.invalid'));
		const amounts: Record<string, string | undefined> = {};
		for (const field of ['total', 'open', 'value'] as const) {
			const typed = form[field].trim();
			const amount = typed === '' ? undefined : parseAmount(typed);
			if (amount === null || (field === 'total' && amount === undefined))
				return show(field, v.notANumber);
			amounts[field] = amount === undefined ? undefined : toApi(amount);
		}
		const word = (text: string) => text.trim() || undefined;
		saving = true;
		try {
			const params = {
				path: { company: companyId },
				header: { 'Idempotency-Key': idempotencyKey() }
			};
			const content = {
				credit: form.credit || undefined,
				number: form.number.trim(),
				date: form.date,
				due: word(form.due),
				reference: word(form.reference),
				currency: word(form.currency)?.toUpperCase(),
				total: amounts.total!,
				open: amounts.open,
				value: foreign ? amounts.value : undefined
			};
			const saved =
				kind === 'customer'
					? await unwrap(
							api.POST('/companies/{company}/existing-invoices', {
								params,
								body: { ...content, customer: form.party }
							})
						)
					: await unwrap(
							api.POST('/companies/{company}/existing-supplier-invoices', {
								params,
								body: { ...content, supplier: form.party }
							})
						);
			toast.success(e.saved(saved.number ?? ''));
			open = false;
			await onsaved(saved);
		} catch (error) {
			const said = describeFailure(error);
			if (said.field) await show(said.field, said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	function oninput(event: Event) {
		if (event.target instanceof HTMLElement && event.target.dataset.field === wrong.field)
			wrong = { field: '', message: '' };
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-2xl">
		<Dialog.Header>
			<Dialog.Title>{e.title}</Dialog.Title>
			<Dialog.Description>
				{kind === 'customer' ? e.help : t.supplierInvoices.existingHelp}
			</Dialog.Description>
		</Dialog.Header>
		<form
			id="existing-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
			{oninput}
			onchange={oninput}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div class="flex flex-col gap-1.5">
				<Label id="existing-party-label" for="existing-party">
					{kind === 'customer' ? v.customer : t.supplierInvoices.supplier} *
				</Label>
				<RegisterCombobox
					id="existing-party"
					labelledby="existing-party-label"
					describedby={problem(kind) ? 'existing-party-problem' : undefined}
					emptyText={t.parties.noMatch}
					invalid={problem(kind) !== undefined}
					data-field={kind}
					{chosen}
					bind:value={form.party}
					search={async (text: string) =>
						(await listParties(companyId, kind, { text, limit: 30 })).items.map(partyChoice)}
					onchosen={(choice: Choice | null) => (chosen = choice)}
				/>
				{#if problem(kind)}
					<p id="existing-party-problem" class="text-xs text-destructive">
						{problem(kind)}
					</p>
				{/if}
			</div>
			<div class="grid gap-4 sm:grid-cols-3">
				<TextField
					id="existing-number"
					label={v.number}
					required
					maxlength={40}
					inputClass="font-mono"
					problem={problem('number')}
					data-field="number"
					bind:value={form.number}
				/>
				<DateField
					id="existing-date"
					label={v.date}
					required
					problem={problem('date')}
					data-field="date"
					bind:value={form.date}
				/>
				<DateField
					id="existing-due"
					label={v.due}
					base={form.date}
					placeholder={v.byTerms}
					problem={problem('due')}
					data-field="due"
					bind:value={form.due}
				/>
			</div>
			<div class="grid gap-4 sm:grid-cols-3">
				<TextField
					id="existing-total"
					label={v.total}
					required
					inputClass="amount"
					inputmode="decimal"
					problem={problem('total')}
					data-field="total"
					bind:value={form.total}
				/>
				<TextField
					id="existing-open"
					label={e.left}
					help={e.leftHelp}
					inputClass="amount"
					inputmode="decimal"
					problem={problem('open')}
					data-field="open"
					bind:value={form.open}
				/>
				<TextField
					id="existing-reference"
					label={v.reference}
					maxlength={40}
					inputClass="font-mono"
					problem={problem('reference')}
					data-field="reference"
					bind:value={form.reference}
				/>
			</div>
			<div class="grid gap-4 sm:grid-cols-3">
				<TextField
					id="existing-currency"
					label={t.parties.currency}
					maxlength={3}
					placeholder={currency}
					inputClass="font-mono uppercase"
					problem={problem('currency')}
					data-field="currency"
					bind:value={form.currency}
				/>
				{#if foreign}
					<TextField
						id="existing-value"
						class="sm:col-span-2"
						label={e.value(currency)}
						help={e.valueHelp}
						inputClass="amount"
						inputmode="decimal"
						problem={problem('value')}
						data-field="value"
						bind:value={form.value}
					/>
				{/if}
			</div>
			<label class="flex items-center gap-2 text-sm">
				<input type="checkbox" class="size-4" bind:checked={form.credit} />
				{e.credit}
			</label>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="existing-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
