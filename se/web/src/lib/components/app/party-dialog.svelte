<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A customer or a supplier, written or changed. Opened by whoever owns it,
with openWith().
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { choosable } from '#lib/invoices/books.js';
	import { daysOf, partyForm, toNewParty, type PartyForm } from '#lib/invoices/party-form.js';
	import { saveParty, type Party, type PartyKind } from '#lib/invoices/registers.js';
	import type { DraftAccount } from '#lib/vouchers/draft.js';
	import AccountCombobox from './account-combobox.svelte';
	import NativeSelect from './native-select.svelte';
	import TextField from './text-field.svelte';

	let {
		companyId,
		kind,
		accounts,
		onsaved,
		onconflict
	}: {
		companyId: string;
		kind: PartyKind;
		accounts: ReadonlyMap<string, DraftAccount>;
		onsaved: (party: Party) => void | Promise<void>;
		/** Someone else changed it first: what is shown is out of date. */
		onconflict?: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const p = $derived(t.parties);
	const k = $derived(p[kind]);

	let open = $state(false);
	let editing = $state<Party | null>(null);
	let form = $state<PartyForm>(partyForm(null));
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);

	export function openWith(party: Party | null, name = '') {
		editing = party;
		form = { ...partyForm(party), ...(party ? {} : { name }) };
		wrong = { field: '', message: '' };
		failure = '';
		open = true;
	}

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
	const selectable = $derived(choosable(accounts, [form.account]));
	const ways = $derived(
		kind === 'customer'
			? (['domestic', 'construction', 'eu', 'export'] as const)
			: (['domestic', 'construction', 'eu', 'import'] as const)
	);

	async function show(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#party-form [aria-invalid="true"]');
		// A field in a part that is folded: the part is opened for it.
		marked?.closest('details')?.setAttribute('open', '');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (saving) return;
		failure = '';
		if (form.name.trim() === '') return show('name', i18n.error(`${kind}.name-missing`));
		if (daysOf(form.payment_days) === null)
			return show('payment_days', i18n.error('payment-days.invalid'));
		saving = true;
		try {
			const saved = await saveParty(companyId, kind, toNewParty(form), editing);
			toast.success(editing ? p.saved(saved.name) : p.added(saved.name));
			open = false;
			await onsaved(saved);
		} catch (error) {
			const said = describeFailure(error);
			if (said.conflict) {
				open = false;
				toast.error(said.message);
				await onconflict?.();
			} else if (said.field) await show(said.field, said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	/* What was wrong with a field is taken away when the field is changed. */
	function oninput(event: Event) {
		if (event.target instanceof HTMLElement && event.target.dataset.field === wrong.field)
			wrong = { field: '', message: '' };
	}
</script>

{#snippet field(name: keyof PartyForm, label: string, more: Record<string, unknown> = {})}
	<TextField
		id="party-{name}"
		{label}
		problem={problem(name)}
		data-field={name}
		{name}
		value={form[name] as string}
		oninput={(event: { currentTarget: HTMLInputElement }) =>
			((form[name] as string) = event.currentTarget.value)}
		{...more}
	/>
{/snippet}

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-3xl">
		<Dialog.Header>
			<Dialog.Title>{editing ? p.editTitle(editing.name) : k.add}</Dialog.Title>
			<Dialog.Description>{k.formHelp}</Dialog.Description>
		</Dialog.Header>
		<form
			id="party-form"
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
			<div class="grid gap-4 sm:grid-cols-[3fr_1fr]">
				{@render field('name', p.name, { required: true, maxlength: 200 })}
				{@render field('number', p.number, {
					maxlength: 40,
					placeholder: editing ? undefined : p.numberNext,
					inputClass: 'font-mono'
				})}
			</div>
			<label class="flex items-center gap-2 text-sm">
				<input type="checkbox" class="size-4" bind:checked={form.person} />
				{p.person}
			</label>
			<div class="grid gap-4 sm:grid-cols-2">
				{@render field(
					'organisation_number',
					form.person ? p.personalNumber : p.organisationNumber,
					{ maxlength: 40, spellcheck: 'false', inputClass: 'font-mono' }
				)}
				{@render field('vat_number', p.vatNumber, {
					maxlength: 30,
					spellcheck: 'false',
					placeholder: 'SE556000000101',
					inputClass: 'font-mono'
				})}
			</div>

			<fieldset class="flex flex-col gap-4">
				<legend class="mb-2 text-sm font-medium">{p.address}</legend>
				<div class="flex flex-col gap-1.5">
					<Label for="party-address.street">{p.street}</Label>
					<Textarea
						id="party-address.street"
						class="min-h-9"
						rows={1}
						autocomplete="off"
						maxlength={200}
						data-field="address.street"
						aria-invalid={problem('address.street') ? 'true' : undefined}
						bind:value={form['address.street']}
					/>
				</div>
				<div class="grid gap-4 sm:grid-cols-[1fr_2fr_1fr]">
					{@render field('address.postal_code', p.postalCode, { maxlength: 20 })}
					{@render field('address.city', p.city, { maxlength: 100 })}
					{@render field('address.country', p.country, {
						maxlength: 2,
						placeholder: 'SE',
						help: p.countryHelp
					})}
				</div>
			</fieldset>

			<div class="grid gap-4 sm:grid-cols-3">
				{@render field('contact', p.contact, {
					maxlength: 200,
					help: kind === 'customer' ? p.contactHelp : undefined
				})}
				{@render field('email', p.email, {
					type: 'email',
					maxlength: 254,
					spellcheck: 'false'
				})}
				{@render field('phone', p.phone, { type: 'tel', maxlength: 50 })}
			</div>

			<div class="grid gap-4 sm:grid-cols-2">
				<div class="flex flex-col gap-1.5">
					<Label for="party-vat">{k.vat}</Label>
					<NativeSelect id="party-vat" data-field="vat" bind:value={form.vat}>
						{#each ways as way (way)}
							<option value={way}>{p.vatWays[way]}</option>
						{/each}
					</NativeSelect>
				</div>
				{@render field('payment_days', p.paymentDays, {
					maxlength: 3,
					inputmode: 'numeric',
					help: k.paymentDaysHelp
				})}
			</div>

			{#if kind === 'supplier'}
				<fieldset>
					<legend class="mb-2 text-sm font-medium">{p.payTo}</legend>
					<div class="grid gap-4 sm:grid-cols-2">
						{@render field('pay_to.bankgiro', 'Bankgiro', { inputClass: 'font-mono' })}
						{@render field('pay_to.plusgiro', 'Plusgiro', { inputClass: 'font-mono' })}
						{@render field('pay_to.iban', 'IBAN', { inputClass: 'font-mono' })}
						{@render field('pay_to.bic', 'BIC', { inputClass: 'font-mono' })}
					</div>
				</fieldset>
			{/if}

			<details class="rounded-lg border px-3 py-2">
				<summary class="cursor-pointer text-sm font-medium">{p.more}</summary>
				<div class="flex flex-col gap-4 py-3">
					<div class="grid gap-4 sm:grid-cols-3">
						<div class="flex flex-col gap-1.5">
							<Label for="party-language">{k.language}</Label>
							<NativeSelect id="party-language" bind:value={form.language}>
								<option value="">{p.asSettings}</option>
								<option value="sv">{p.languages.sv}</option>
								<option value="en">{p.languages.en}</option>
							</NativeSelect>
						</div>
						{@render field('currency', p.currency, {
							maxlength: 3,
							placeholder: 'SEK',
							inputClass: 'font-mono uppercase'
						})}
						<div class="flex flex-col gap-1.5">
							<Label id="party-account-label" for="party-account">{k.account}</Label>
							<AccountCombobox
								id="party-account"
								accounts={selectable}
								emptyText={t.vouchers.noAccount}
								labelledby="party-account-label"
								describedby="party-account-help"
								invalid={problem('account') !== undefined}
								data-field="account"
								bind:value={form.account}
							/>
							<p id="party-account-help" class="text-xs text-muted-foreground">{p.accountHelp}</p>
						</div>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="party-note">{p.note}</Label>
						<Textarea
							id="party-note"
							rows={2}
							maxlength={1000}
							aria-describedby="party-note-help"
							data-field="note"
							bind:value={form.note}
						/>
						<p id="party-note-help" class="text-xs text-muted-foreground">{p.noteHelp}</p>
					</div>
					<label class="flex items-center gap-2 text-sm">
						<input type="checkbox" class="size-4" bind:checked={form.hidden} />
						{p.hidden}
					</label>
				</div>
			</details>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="party-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
