<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What the invoices say of the company, how it is paid, how numbers are
written, and which accounts are posted on.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ChangedElsewhere from '#lib/components/app/changed-elsewhere.svelte';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import DateField from '#lib/components/app/date-field.svelte';
	import InvoiceLogo from '#lib/components/app/invoice-logo.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import NumberFormatField from '#lib/components/app/number-format-field.svelte';
	import TextField from '#lib/components/app/text-field.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import { fiscalYearStart, today } from '#lib/dates.js';
	import { choosable, loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import { formatApi } from '#lib/money.js';
	import { settingsForm, toNewSettings, type SettingsForm } from '#lib/invoices/settings-form.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.invoiceSettings);
	const p = $derived(t.parties);
	const mayWrite = $derived(company.can('company.write'));

	let invoicing = $state.raw<Invoicing | null>(null);
	let settings = $state.raw<Schemas['InvoiceSettings'] | null>(null);
	let series = $state<string[]>([]);
	let form = $state<SettingsForm | null>(null);
	let failure = $state('');
	let conflict = $state(false);
	let wrong = $state({ field: '', message: '' });
	let saving = $state(false);

	const keysOf = (read: Invoicing) => read.rules.accounts.map((one) => one.key);

	async function load() {
		if (!company.info) return;
		try {
			const [read, codes] = await Promise.all([
				loadInvoicing(company.info),
				unwrap(
					api.GET('/companies/{company}/series', { params: { path: { company: params.company } } })
				)
			]);
			invoicing = read;
			settings = read.settings;
			series = codes.items.map((one) => one.code);
			form = settingsForm(read.settings, keysOf(read), i18n.language);
			failure = '';
			conflict = false;
			elsewhere = '';
			wrong = { field: '', message: '' };
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* Somebody else saved the settings while they were being changed here:
	 * who. One who has changed nothing is shown what is saved now. */
	let elsewhere = $state('');
	const untouched = $derived(
		!!form &&
			!!settings &&
			!!invoicing &&
			JSON.stringify(form) ===
				JSON.stringify(settingsForm(settings, keysOf(invoicing), i18n.language))
	);
	follow(
		() => ['invoice-settings'],
		(by) => {
			if (untouched) return load();
			elsewhere = live.who(by);
		}
	);
	$effect(() => {
		if (company.info) untrack(() => void (settings === null && load()));
	});

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
	const selectable = $derived(
		invoicing && form ? choosable(invoicing.accounts, Object.values(form.accounts)) : []
	);

	async function show(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#settings-form [aria-invalid="true"]');
		marked?.closest('details')?.setAttribute('open', '');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (!form || !settings || saving) return;
		failure = '';
		conflict = false;
		wrong = { field: '', message: '' };
		const read = toNewSettings(form);
		if ('field' in read)
			return show(
				read.field,
				read.field.endsWith('_days') ? i18n.error('payment-days.invalid') : t.invoices.notANumber
			);
		saving = true;
		try {
			settings = await unwrap(
				api.PUT('/companies/{company}/invoice-settings', {
					params: {
						path: { company: params.company },
						header: { 'If-Match': `"${settings.etag}"` }
					},
					body: read
				})
			);
			form = settingsForm(settings, invoicing ? keysOf(invoicing) : [], i18n.language);
			toast.success(s.saved);
		} catch (error) {
			const said = describeFailure(error);
			conflict = said.conflict;
			if (said.field) await show(said.field, said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	/** To the other method, from the fiscal year that is now. */
	function changeMethod() {
		form?.methods.push({
			from: fiscalYearStart(today(), company.info?.fiscal_year_start ?? '01-01'),
			method: form.methods.at(-1)?.method === 'cash' ? 'invoice' : 'cash'
		});
	}

	/** The last ones that the program knows, or the company has added. */
	const known = $derived(
		(invoicing?.rules.reference_rates ?? [])
			.slice(-3)
			.map(
				(one) => `${one.from}: ${formatApi(one.rate, { language: i18n.language, decimals: 0 })} %`
			)
			.join(', ')
	);

	const invoicePresets = ['F-{nr:3}', '{nr}', '{år}{nr:4}', '{år2}{nr:4}', '{typ}{år}-{nr:4}'];
	const registerPresets = ['{nr}', '{nr:4}', 'K{nr:4}'];
	const series4 = $derived([
		['invoice_numbers', s.invoiceNumbers, 'invoice', invoicePresets],
		['customer_numbers', s.customerNumbers, 'register', registerPresets],
		['supplier_numbers', s.supplierNumbers, 'register', registerPresets],
		['article_numbers', s.articleNumbers, 'register', registerPresets]
	] as const);
</script>

{#snippet field(
	name: Exclude<
		keyof SettingsForm,
		| 'f_tax'
		| 'round_total'
		| 'late_compensation'
		| 'accounts'
		| 'reference_rates'
		| 'methods'
		| 'invoice_numbers'
		| 'customer_numbers'
		| 'supplier_numbers'
		| 'article_numbers'
	>,
	label: string,
	more: Record<string, unknown> = {}
)}
	{#if form}
		<TextField
			id="settings-{name}"
			{label}
			problem={problem(name)}
			value={form[name]}
			oninput={(event: { currentTarget: HTMLInputElement }) => {
				if (form) form[name] = event.currentTarget.value;
				if (wrong.field === name) wrong = { field: '', message: '' };
			}}
			{...more}
		/>
	{/if}
{/snippet}

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{s.title}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">
		{s.intro}
		<a class="underline" href={resolve('/c/[company]/settings', { company: params.company })}>
			{t.settings.title}
		</a>
	</p>

	<PresenceNote resource="invoice-settings" editing={mayWrite && !untouched} />
	{#if elsewhere}
		<ChangedElsewhere who={elsewhere} onread={() => void load()} />
	{/if}

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Description>
				{failure}
				{#if conflict}
					<Button type="button" variant="outline" size="sm" onclick={load}>
						{t.invoices.readAgain}
					</Button>
				{/if}
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !form || !settings || !invoicing}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else}
		{#if settings.remarks.length > 0}
			<Alert.Root>
				<Alert.Description>
					{#each settings.remarks as remark (remark)}
						<p>{p.remarks[remark as keyof typeof p.remarks] ?? remark}</p>
					{/each}
				</Alert.Description>
			</Alert.Root>
		{/if}
		<section class="rounded-lg border p-4">
			<InvoiceLogo
				companyId={params.company}
				logo={settings.logo}
				{mayWrite}
				onchanged={(changed: Schemas['InvoiceSettings']) => (settings = changed)}
			/>
		</section>
		<form
			id="settings-form"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
		>
			<fieldset disabled={!mayWrite} class="flex flex-col gap-6">
				<section class="flex flex-col gap-4 rounded-lg border p-4" aria-labelledby="set-company">
					<h2 id="set-company" class="font-medium">{s.companyTitle}</h2>
					<div class="flex flex-col gap-1.5">
						<Label for="settings-address.street">{p.street}</Label>
						<Textarea
							id="settings-address.street"
							class="min-h-9"
							rows={1}
							maxlength={200}
							aria-invalid={problem('address.street') ? 'true' : undefined}
							bind:value={form['address.street']}
						/>
					</div>
					<div class="grid gap-4 sm:grid-cols-[1fr_2fr_1fr]">
						{@render field('address.postal_code', p.postalCode, { maxlength: 20 })}
						{@render field('address.city', p.city, { maxlength: 100 })}
						{@render field('address.country', p.country, { maxlength: 2, placeholder: 'SE' })}
					</div>
					<div class="grid gap-4 sm:grid-cols-2">
						{@render field('seat', s.seat, { maxlength: 100, help: s.seatHelp })}
						{@render field('vat_number', p.vatNumber, {
							maxlength: 30,
							placeholder: 'SE556000000101',
							inputClass: 'font-mono'
						})}
					</div>
					<div class="grid gap-4 sm:grid-cols-3">
						{@render field('email', p.email, { type: 'email', maxlength: 254 })}
						{@render field('phone', p.phone, { type: 'tel', maxlength: 50 })}
						{@render field('website', s.website, { maxlength: 200 })}
					</div>
					<label class="flex items-center gap-2 text-sm">
						<input type="checkbox" class="size-4" bind:checked={form.f_tax} />
						{s.fTax}
					</label>
				</section>

				<section class="flex flex-col gap-4 rounded-lg border p-4" aria-labelledby="set-payment">
					<h2 id="set-payment" class="font-medium">{s.paymentTitle}</h2>
					<div class="grid gap-4 sm:grid-cols-2">
						{@render field('pay_to.bankgiro', 'Bankgiro', { inputClass: 'font-mono' })}
						{@render field('pay_to.plusgiro', 'Plusgiro', { inputClass: 'font-mono' })}
						{@render field('pay_to.iban', 'IBAN', { inputClass: 'font-mono' })}
						{@render field('pay_to.bic', 'BIC', { inputClass: 'font-mono' })}
						{@render field('payment_days', p.paymentDays, { maxlength: 3, inputmode: 'numeric' })}
						<div class="flex flex-col gap-1.5">
							<Label for="settings-language">{p.customer.language}</Label>
							<NativeSelect id="settings-language" bind:value={form.language}>
								<option value="sv">{p.languages.sv}</option>
								<option value="en">{p.languages.en}</option>
							</NativeSelect>
						</div>
					</div>
					<label class="flex items-center gap-2 text-sm">
						<input type="checkbox" class="size-4" bind:checked={form.round_total} />
						{s.roundTotal}
					</label>
					<div class="flex flex-col gap-1.5">
						<Label for="settings-text">{s.text}</Label>
						<Textarea id="settings-text" rows={2} maxlength={1000} bind:value={form.text} />
					</div>
				</section>

				<section class="flex flex-col gap-4 rounded-lg border p-4" aria-labelledby="set-late">
					<h2 id="set-late" class="font-medium">{s.lateTitle}</h2>
					<p class="text-sm text-muted-foreground">{s.lateHelp}</p>
					<div class="grid gap-4 sm:grid-cols-2">
						<div class="flex flex-col gap-1.5">
							<Label for="settings-late_interest">{s.lateInterest}</Label>
							<NativeSelect id="settings-late_interest" bind:value={form.late_interest}>
								<option value="law">{s.lateWays.law}</option>
								<option value="agreed">{s.lateWays.agreed}</option>
								<option value="none">{s.lateWays.none}</option>
							</NativeSelect>
						</div>
						{#if form.late_interest === 'agreed'}
							{@render field('late_interest_rate', s.lateRate, {
								inputmode: 'decimal',
								inputClass: 'amount',
								required: true
							})}
						{/if}
						{@render field('reminder_fee', s.reminderFee(company.info?.currency ?? ''), {
							inputmode: 'decimal',
							inputClass: 'amount',
							help: s.reminderFeeHelp
						})}
						{@render field('reminder_days', s.reminderDays, {
							maxlength: 3,
							inputmode: 'numeric'
						})}
					</div>
					<div class="flex flex-col gap-1">
						<label class="flex items-center gap-2 text-sm">
							<input
								type="checkbox"
								class="size-4"
								aria-describedby="settings-late_compensation-help"
								bind:checked={form.late_compensation}
							/>
							{s.lateCompensation}
						</label>
						<p id="settings-late_compensation-help" class="text-xs text-muted-foreground">
							{s.lateCompensationHelp}
						</p>
					</div>
					<fieldset class="flex flex-col gap-3">
						<legend class="mb-1 text-sm font-medium">{s.rates}</legend>
						<p class="text-sm text-muted-foreground">{s.ratesHelp(known)}</p>
						{#each form.reference_rates as rate, index (rate)}
							{@const at = `reference_rates[${index}]`}
							<div class="flex flex-wrap items-start gap-3">
								<DateField
									id="settings-rate-from-{index}"
									class="w-40"
									label={s.rateFrom}
									problem={problem(`${at}.from`)}
									bind:value={rate.from}
								/>
								<TextField
									id="settings-rate-{index}"
									class="w-32"
									label={s.rate}
									inputmode="decimal"
									inputClass="amount"
									problem={problem(`${at}.rate`)}
									bind:value={rate.rate}
								/>
								<Button
									type="button"
									variant="ghost"
									size="icon"
									class="mt-5"
									aria-label={s.rateRemove(rate.from)}
									onclick={() => form?.reference_rates.splice(index, 1)}
								>
									<Trash2Icon aria-hidden="true" />
								</Button>
							</div>
						{/each}
						{#if problem('reference_rates')}
							<p class="text-xs text-destructive" role="alert">{problem('reference_rates')}</p>
						{/if}
						{#if mayWrite}
							<div>
								<Button
									type="button"
									variant="outline"
									size="sm"
									onclick={() => form?.reference_rates.push({ from: '', rate: '' })}
								>
									<PlusIcon aria-hidden="true" />
									{s.rateAdd}
								</Button>
							</div>
						{/if}
					</fieldset>
				</section>

				<section class="flex flex-col gap-4 rounded-lg border p-4" aria-labelledby="set-method">
					<h2 id="set-method" class="font-medium">{s.methodTitle}</h2>
					<p class="text-sm text-muted-foreground">{s.methodHelp}</p>
					<p class="text-sm text-muted-foreground">{s.methodChange}</p>
					<p class="text-sm">
						{form.methods[0]?.from ? s.methodBefore(form.methods[0].from) : s.methodOnly}
					</p>
					{#each form.methods as change, index (change)}
						<div class="flex flex-wrap items-start gap-3">
							<DateField
								id="settings-method-from-{index}"
								class="w-56"
								label={s.methodFrom}
								problem={problem(`methods[${index}].from`) ??
									(index === 0 ? problem('methods') : undefined)}
								bind:value={change.from}
							/>
							<div class="flex flex-col gap-1.5">
								<Label for="settings-method-{index}">{s.method}</Label>
								<NativeSelect id="settings-method-{index}" bind:value={change.method}>
									<option value="cash">{s.methods.cash}</option>
									<option value="invoice">{s.methods.invoice}</option>
								</NativeSelect>
							</div>
							<Button
								type="button"
								variant="ghost"
								size="icon"
								class="mt-5"
								aria-label={s.methodRemove(change.from)}
								onclick={() => form?.methods.splice(index, 1)}
							>
								<Trash2Icon aria-hidden="true" />
							</Button>
						</div>
					{/each}
					{#if form.methods.length === 0 && problem('methods')}
						<p class="text-xs text-destructive" role="alert">{problem('methods')}</p>
					{/if}
					{#if mayWrite}
						<div>
							<Button type="button" variant="outline" size="sm" onclick={changeMethod}>
								<PlusIcon aria-hidden="true" />
								{s.methodAdd}
							</Button>
						</div>
					{/if}
				</section>

				<section class="flex flex-col gap-4 rounded-lg border p-4" aria-labelledby="set-numbers">
					<h2 id="set-numbers" class="font-medium">{s.numbersTitle}</h2>
					<p class="text-sm text-muted-foreground">{s.numbersHelp}</p>
					<dl class="grid grid-cols-[auto_1fr] gap-x-4 gap-y-0.5 text-xs text-muted-foreground">
						{#each Object.entries(s.variables) as [name, meaning] (name)}
							<dt class="font-mono">{`{${name}}`}</dt>
							<dd>{meaning}</dd>
						{/each}
					</dl>
					{#each series4 as [name, label, use, presets] (name)}
						<NumberFormatField
							companyId={params.company}
							id="settings-{name}"
							{label}
							{use}
							{presets}
							firstFixed={use === 'invoice' && settings.numbers_begun}
							problem={problem(`${name}.format`)}
							firstProblem={problem(`${name}.first`)}
							bind:format={form[name].format}
							bind:first={form[name].first}
						/>
					{/each}
				</section>

				<details class="rounded-lg border p-4">
					<summary class="cursor-pointer font-medium">{s.accountsTitle}</summary>
					<div class="flex flex-col gap-4 pt-4">
						<div class="grid gap-4 sm:grid-cols-2">
							{#each [['invoice_series', s.invoiceSeries], ['payment_series', s.paymentSeries], ['supplier_invoice_series', s.supplierInvoiceSeries]] as const as [name, label] (name)}
								<div class="flex flex-col gap-1.5">
									<Label for="settings-{name}">{label}</Label>
									<NativeSelect
										id="settings-{name}"
										aria-invalid={problem(name) ? 'true' : undefined}
										bind:value={form[name]}
									>
										<option value="">{t.templates.defaultSeries}</option>
										{#each series as code (code)}<option value={code}>{code}</option>{/each}
									</NativeSelect>
								</div>
							{/each}
						</div>
						<p class="text-sm text-muted-foreground">{s.accountsHelp}</p>
						<div class="grid gap-x-6 gap-y-2 sm:grid-cols-[1fr_8rem]">
							{#each invoicing.rules.accounts as rule (rule.key)}
								<Label id="settings-account-label-{rule.key}" for="settings-account-{rule.key}">
									{rule.title} ({rule.number})
								</Label>
								<AccountCombobox
									id="settings-account-{rule.key}"
									accounts={selectable}
									emptyText={t.vouchers.noAccount}
									labelledby="settings-account-label-{rule.key}"
									invalid={problem(`accounts.${rule.key}`) !== undefined}
									bind:value={form.accounts[rule.key]}
								/>
							{/each}
						</div>
					</div>
				</details>
				{#if mayWrite}
					<div><Button type="submit" disabled={saving}>{t.common.save}</Button></div>
				{/if}
			</fieldset>
		</form>
	{/if}
</div>
