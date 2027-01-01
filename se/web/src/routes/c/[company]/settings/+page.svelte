<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The settings of a company: its details, the layout of its reports, its
voucher series and, behind the gateway, the mail account it sends from. What was settled when the books were set up (currency,
language, the start of the fiscal year) is shown and cannot be changed.
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import MailAccount from '#lib/components/app/mail-account.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { isDate, parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.settings);
	const info = $derived(company.info);
	const mayWrite = $derived(company.can('company.write'));
	const path = $derived({ params: { path: { company: params.company } } });

	let series = $state<Schemas['Series'][]>([]);
	let layouts = $state<Schemas['ReportLayout'][]>([]);
	let accounts = $state<Schemas['Account'][]>([]);
	let failure = $state('');

	async function load() {
		try {
			const [readSeries, readLayouts, readAccounts] = await Promise.all([
				unwrap(api.GET('/companies/{company}/series', path)),
				unwrap(api.GET('/report-layouts')),
				unwrap(api.GET('/companies/{company}/accounts', path))
			]);
			series = readSeries.items;
			layouts = readLayouts.items;
			accounts = readAccounts.items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void params.company;
		untrack(() => void load());
	});

	async function focus(id: string) {
		await tick();
		document.getElementById(id)?.focus();
	}

	/* --- The company's details -------------------------------------------- */

	let name = $state('');
	let organisationNumber = $state('');
	let legalForm = $state('');
	let defaultSeries = $state('');
	let deferral = $state('month');
	let layout = $state('');
	let nameProblem = $state('');
	let vatPeriod = $state('');
	let vatStart = $state('');
	let vatAbove = $state(false);
	let vatSettlement = $state('');
	let vatRounding = $state('');
	/** What is wrong with the fields for VAT, by the API's name for them. */
	let vatProblems = $state<Record<string, string>>({});
	let detailsFailure = $state('');
	let saving = $state(false);

	/* What the form says, as it is filled from a company. */
	const valuesOf = (from: Schemas['Company']) => ({
		name: from.name,
		organisationNumber: from.organisation_number ?? '',
		legalForm: from.legal_form ?? '',
		defaultSeries: from.default_series,
		deferral: from.deferral as string,
		layout: from.report_layout ?? '',
		vatPeriod: from.vat_period ?? '',
		vatStart: from.vat_start ?? '',
		vatAbove: from.vat_above_40_million ?? false,
		vatSettlement: from.vat_settlement_account ?? '',
		vatRounding: from.vat_rounding_account ?? ''
	});
	type Values = ReturnType<typeof valuesOf>;
	const written = (): Values => ({
		name,
		organisationNumber,
		legalForm,
		defaultSeries,
		deferral,
		layout,
		vatPeriod,
		vatStart,
		vatAbove,
		vatSettlement,
		vatRounding
	});

	function put(values: Values) {
		({
			name,
			organisationNumber,
			legalForm,
			defaultSeries,
			deferral,
			layout,
			vatPeriod,
			vatStart,
			vatAbove,
			vatSettlement,
			vatRounding
		} = values);
	}

	function fill(from: Schemas['Company']) {
		put(valuesOf(from));
		nameProblem = '';
		vatProblems = {};
	}

	/* The form shows the company as it was read; it is filled again when
	 * the company is read anew (after a save, here or by someone else).
	 * What was changed here and is not saved stays on top of what somebody
	 * else saved meanwhile. What was said about the last try to save stays
	 * until the next one: that someone else changed the company is told
	 * beside what they changed it to. */
	const same = (one: string | boolean, other: string | boolean) =>
		typeof one === 'string' && typeof other === 'string'
			? one.trim() === other.trim()
			: one === other;
	let filledFor = '';
	let filledFrom: Schemas['Company'] | null = null;
	/* Who changed the company while it was being changed here. */
	let onTopOf = $state('');
	let changedBy: readonly string[] = [];
	follow(
		() => ['company'],
		(by) => void (changedBy = by),
		true
	);
	$effect(() => {
		const etag = company.info?.etag ?? '';
		if (!company.info || etag === filledFor) return;
		untrack(() => {
			const now = company.info!;
			const before = filledFor !== '' && filledFrom?.id === now.id ? valuesOf(filledFrom) : null;
			const typed = written();
			filledFor = etag;
			filledFrom = now;
			fill(now);
			onTopOf = '';
			if (!before) return;
			const filled = valuesOf(now);
			const kept = (Object.keys(typed) as (keyof Values)[]).filter(
				(key) => !same(typed[key], before[key]) && !same(typed[key], filled[key])
			);
			if (kept.length === 0) return;
			put({ ...filled, ...Object.fromEntries(kept.map((key) => [key, typed[key]])) });
			onTopOf = live.who(changedBy);
		});
	});

	const change = $derived.by((): Schemas['CompanyChange'] => {
		if (!info) return {};
		return {
			...(name.trim() !== info.name ? { name: name.trim() } : {}),
			...(organisationNumber.trim() !== (info.organisation_number ?? '')
				? { organisation_number: organisationNumber.trim() }
				: {}),
			...(legalForm !== (info.legal_form ?? '')
				? { legal_form: legalForm as NonNullable<Schemas['CompanyChange']['legal_form']> }
				: {}),
			...(defaultSeries !== info.default_series ? { default_series: defaultSeries } : {}),
			...(deferral !== info.deferral ? { deferral: deferral as 'month' | 'quarter' } : {}),
			...(layout !== (info.report_layout ?? '') && layout ? { report_layout: layout } : {}),
			...(vatPeriod && vatPeriod !== (info.vat_period ?? '')
				? { vat_period: vatPeriod as NonNullable<Schemas['CompanyChange']['vat_period']> }
				: {}),
			...(vatStart.trim() && vatStart.trim() !== (info.vat_start ?? '')
				? { vat_start: vatStart.trim() }
				: {}),
			...(vatAbove !== (info.vat_above_40_million ?? false)
				? { vat_above_40_million: vatAbove }
				: {}),
			...(vatSettlement !== (info.vat_settlement_account ?? '')
				? { vat_settlement_account: vatSettlement }
				: {}),
			...(vatRounding !== (info.vat_rounding_account ?? '')
				? { vat_rounding_account: vatRounding }
				: {})
		};
	});
	const reportsVat = $derived(vatPeriod !== '' && vatPeriod !== 'none');
	/* The accounts that the VAT can be moved to: they take entries, in the
	 * company's currency. The server says the rest. */
	const selectable = $derived(
		accounts
			.filter((account) => !account.placeholder && account.currency === info?.currency)
			.sort((x, y) => x.number.localeCompare(y.number, 'sv', { numeric: true }))
	);
	const vatFields: Record<string, string> = {
		vat_period: 'company-vat-period',
		vat_start: 'company-vat-start',
		vat_settlement_account: 'company-vat-settlement',
		vat_rounding_account: 'company-vat-rounding'
	};
	const changed = $derived(Object.keys(change).length > 0);

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (saving || !info) return;
		detailsFailure = '';
		nameProblem = name.trim() ? '' : i18n.error('company.name-missing');
		if (nameProblem) return focus('company-name');
		vatProblems = {};
		if (vatStart.trim()) vatStart = parseDateInput(vatStart, today()) ?? vatStart.trim();
		if (vatStart && !isDate(vatStart)) {
			vatProblems = { vat_start: t.posting.dateInvalid };
			return focus('company-vat-start');
		}
		// What was typed and is no account is not the same as nothing typed.
		for (const [field, chosen] of [
			['vat_settlement_account', vatSettlement],
			['vat_rounding_account', vatRounding]
		]) {
			const input = document.getElementById(vatFields[field]);
			if (!chosen && input instanceof HTMLInputElement && input.value.trim()) {
				vatProblems = { [field]: t.vouchers.problems['line.account-unknown'] };
				return focus(vatFields[field]);
			}
		}
		if (!changed) return;
		saving = true;
		try {
			await unwrap(
				api.PATCH('/companies/{company}', {
					params: {
						path: { company: params.company },
						header: { 'If-Match': `"${info.etag}"` }
					},
					body: change
				})
			);
			toast.success(s.saved);
			await Promise.all([company.open(params.company), load()]);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				// Someone else changed the company first: show what is there now.
				detailsFailure = s.changedElsewhere;
				filledFor = '';
				await Promise.all([company.open(params.company), load()]);
			} else if (problem.field === 'name') {
				nameProblem = problem.message;
				await focus('company-name');
			} else if (problem.field in vatFields) {
				vatProblems = { [problem.field]: problem.message };
				await focus(vatFields[problem.field]);
			} else detailsFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	const layoutTitle = (id: string | undefined) =>
		layouts.find((one) => one.id === id)?.title ?? id ?? s.layoutDefault;

	/* --- A new voucher series ---------------------------------------------- */

	let seriesOpen = $state(false);
	let code = $state('');
	let description = $state('');
	let periodType = $state('fiscal-year');
	let codeProblem = $state('');
	let seriesFailure = $state('');

	function openSeries() {
		code = description = codeProblem = seriesFailure = '';
		periodType = 'fiscal-year';
		seriesOpen = true;
	}

	async function addSeries(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		seriesFailure = '';
		code = code.trim().toUpperCase();
		codeProblem = /^[A-Za-z0-9]{1,8}$/.test(code) ? '' : i18n.error('series.code-invalid');
		if (codeProblem) return focus('series-code');
		saving = true;
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/series', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: {
						code,
						description: description.trim(),
						period_type: periodType as 'fiscal-year' | 'continuous'
					}
				})
			);
			seriesOpen = false;
			toast.success(s.seriesAdded(made.code));
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'code') {
				codeProblem = problem.message;
				await focus('series-code');
			} else seriesFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['series', 'accounts'],
		() => load()
	);
</script>

<svelte:head><title>{s.title} – {info?.name ?? t.app.name}</title></svelte:head>

{#if info}
	<div class="mx-auto flex max-w-3xl flex-col gap-8">
		<h1 class="text-xl font-semibold">{s.title}</h1>

		<PresenceNote resource="company" editing={mayWrite && changed} />
		{#if onTopOf}
			<Alert.Root role="status" class="border-amber-600/50" data-kept-on-top>
				<Alert.Description>{t.live.keptOnTop(onTopOf)}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if failure}
			<Alert.Root variant="destructive">
				<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}

		<section class="flex flex-col gap-4" aria-labelledby="settings-details">
			<h2 id="settings-details" class="text-base font-semibold">{s.detailsTitle}</h2>
			{#if mayWrite}
				<form class="flex flex-col gap-4" novalidate onsubmit={save}>
					<div class="flex flex-col gap-1.5">
						<Label for="company-name">{s.name} *</Label>
						<Input
							id="company-name"
							name="name"
							required
							maxlength={200}
							autocomplete="organization"
							aria-invalid={nameProblem ? 'true' : undefined}
							aria-describedby={nameProblem ? 'company-name-error' : undefined}
							bind:value={name}
							oninput={() => (nameProblem = '')}
						/>
						{#if nameProblem}
							<p id="company-name-error" class="text-xs text-destructive">{nameProblem}</p>
						{/if}
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="company-organisation-number">{t.company.organisationNumber}</Label>
						<Input
							id="company-organisation-number"
							name="organisation_number"
							class="w-48"
							maxlength={40}
							autocomplete="off"
							spellcheck="false"
							bind:value={organisationNumber}
						/>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="settings-legal-form">{s.legalForm}</Label>
						<NativeSelect
							id="settings-legal-form"
							name="legal_form"
							class="w-64"
							aria-describedby="settings-legal-form-help"
							bind:value={legalForm}
						>
							<option value="">{s.legalFormOther}</option>
							{#each ['limited-company', 'sole-trader'] as const as form (form)}
								<option value={form}>{s.legalForms[form]}</option>
							{/each}
						</NativeSelect>
						<p id="settings-legal-form-help" class="text-xs text-muted-foreground">
							{s.legalFormHelp}
						</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="company-series">{s.defaultSeries}</Label>
						<NativeSelect
							id="company-series"
							name="default_series"
							class="w-64"
							bind:value={defaultSeries}
						>
							{#each series as one (one.code)}
								<option value={one.code}>
									{one.code}{one.description ? ` – ${one.description}` : ''}
								</option>
							{/each}
							{#if !series.some((one) => one.code === defaultSeries)}
								<option value={defaultSeries}>{defaultSeries}</option>
							{/if}
						</NativeSelect>
						<p class="text-xs text-muted-foreground">{s.defaultSeriesHelp}</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="company-deferral">{s.deferral}</Label>
						<NativeSelect
							id="company-deferral"
							name="deferral"
							class="w-64"
							aria-describedby="company-deferral-help"
							bind:value={deferral}
						>
							<option value="month">{s.deferralMonth}</option>
							<option value="quarter">{s.deferralQuarter}</option>
						</NativeSelect>
						<p id="company-deferral-help" class="text-xs text-muted-foreground">{s.deferralHelp}</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="company-layout">{s.layout}</Label>
						<NativeSelect
							id="company-layout"
							name="report_layout"
							class="w-64"
							aria-describedby="company-layout-help"
							bind:value={layout}
						>
							{#if !info.report_layout}
								<option value="">{s.layoutDefault}</option>
							{/if}
							{#each layouts as one (one.id)}
								<option value={one.id}>{one.title}</option>
							{/each}
						</NativeSelect>
						<p id="company-layout-help" class="text-xs text-muted-foreground">{s.layoutHelp}</p>
					</div>
					{@render vatForm()}
					{#if detailsFailure}
						<Alert.Root variant="destructive" role="alert">
							<Alert.Description>{detailsFailure}</Alert.Description>
						</Alert.Root>
					{/if}
					<div class="flex flex-wrap items-center gap-3">
						<Button type="submit" disabled={saving}>{t.common.save}</Button>
						{#if changed}
							<Button
								type="button"
								variant="outline"
								onclick={() => {
									fill(info);
									detailsFailure = '';
								}}
							>
								{s.reset}
							</Button>
							<span class="text-sm text-muted-foreground" role="status">{s.unsaved}</span>
						{/if}
					</div>
				</form>
			{:else}
				<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-2 text-sm">
					<dt class="text-muted-foreground">{s.name}</dt>
					<dd>{info.name}</dd>
					{#if info.organisation_number}
						<dt class="text-muted-foreground">{t.company.organisationNumber}</dt>
						<dd>{info.organisation_number}</dd>
					{/if}
					<dt id="settings-legal-form" class="text-muted-foreground">{s.legalForm}</dt>
					<dd>{info.legal_form ? s.legalForms[info.legal_form] : s.legalFormOther}</dd>
					<dt class="text-muted-foreground">{s.defaultSeries}</dt>
					<dd>{info.default_series}</dd>
					<dt class="text-muted-foreground">{s.deferral}</dt>
					<dd>{info.deferral === 'quarter' ? s.deferralQuarter : s.deferralMonth}</dd>
					<dt class="text-muted-foreground">{s.layout}</dt>
					<dd>{layoutTitle(info.report_layout)}</dd>
					<dt id="settings-vat" class="text-muted-foreground">{s.vatPeriod}</dt>
					<dd>{info.vat_period ? s.vatPeriods[info.vat_period] : s.vatNotChosen}</dd>
					{#if info.vat_start}
						<dt class="text-muted-foreground">{s.vatStart}</dt>
						<dd class="font-mono">{info.vat_start}</dd>
					{/if}
				</dl>
				<p class="text-sm text-muted-foreground">{s.readOnly}</p>
			{/if}
		</section>

		{#if company.can('invoices.read')}
			<section class="flex flex-col gap-2" aria-labelledby="settings-invoicing">
				<h2 id="settings-invoicing" class="text-base font-semibold">{t.invoices.title}</h2>
				<p class="text-sm">
					<a
						class="text-primary underline underline-offset-4"
						href={resolve('/c/[company]/settings/invoices', { company: params.company })}
					>
						{t.invoiceSettings.link}
					</a>
				</p>
			</section>
		{/if}

		<section class="flex flex-col gap-3" aria-labelledby="settings-fixed">
			<h2 id="settings-fixed" class="text-base font-semibold">{s.fixedTitle}</h2>
			<p class="text-sm text-muted-foreground">{s.fixedHelp}</p>
			<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-2 text-sm">
				<dt class="text-muted-foreground">{t.company.currency}</dt>
				<dd>{info.currency}</dd>
				<dt class="text-muted-foreground">{s.language}</dt>
				<dd>{info.language === 'sv' ? s.swedish : s.english}</dd>
				<dt class="text-muted-foreground">{t.company.fiscalYearStart}</dt>
				<dd class="font-mono">{info.fiscal_year_start}</dd>
				{#if info.chart_template}
					<dt class="text-muted-foreground">{s.chartTemplate}</dt>
					<dd class="font-mono">{info.chart_template}</dd>
				{/if}
			</dl>
		</section>

		<section class="flex flex-col gap-3" aria-labelledby="settings-series">
			<div class="flex flex-wrap items-center justify-between gap-3">
				<h2 id="settings-series" class="text-base font-semibold">{s.seriesTitle}</h2>
				{#if mayWrite}
					<Button type="button" variant="outline" onclick={openSeries}>{s.addSeries}</Button>
				{/if}
			</div>
			<p class="text-sm text-muted-foreground">{s.seriesHelp}</p>
			<div class="overflow-x-auto rounded-lg border">
				<table class="w-full text-sm">
					<caption class="sr-only">{s.seriesTitle}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="w-44 px-3 py-2 font-medium">{s.code}</th>
							<th scope="col" class="px-3 py-2 font-medium">{s.description}</th>
							<th scope="col" class="px-3 py-2 font-medium">{s.numbering}</th>
						</tr>
					</thead>
					<tbody>
						{#each series as one (one.code)}
							<tr class="border-b last:border-b-0">
								<th scope="row" class="px-3 py-2 text-left font-mono font-medium whitespace-nowrap">
									{one.code}
									{#if one.is_default}
										<Badge variant="secondary" class="ml-2 font-sans">{s.isDefault}</Badge>
									{/if}
								</th>
								<td class="px-3 py-2">{one.description}</td>
								<td class="px-3 py-2">
									{one.period_type === 'continuous' ? s.continuous : s.perYear}
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
		</section>

		{#if company.can('mail.send')}
			<section class="flex flex-col gap-3" aria-labelledby="settings-mail">
				<h2 id="settings-mail" class="text-base font-semibold">{t.mail.accountTitle}</h2>
				<p class="text-sm text-muted-foreground">{t.mail.accountHelp}</p>
				<MailAccount companyId={params.company} mayChange={company.can('mail.manage')} />
			</section>
		{/if}
	</div>
{/if}

{#snippet vatForm()}
	<fieldset
		class="flex flex-col gap-4 rounded-lg border p-4"
		oninput={() => {
			// What was wrong is looked at again when it is saved.
			vatProblems = {};
		}}
	>
		<legend id="settings-vat" class="px-1 text-sm font-semibold">{s.vatTitle}</legend>
		<div class="flex flex-col gap-1.5">
			<Label for="company-vat-period">{s.vatPeriod}</Label>
			<NativeSelect
				id="company-vat-period"
				name="vat_period"
				class="w-64"
				aria-invalid={vatProblems.vat_period ? 'true' : undefined}
				aria-describedby={vatProblems.vat_period ? 'company-vat-period-error' : undefined}
				bind:value={vatPeriod}
			>
				{#if !info?.vat_period}
					<option value="">{s.vatNotChosen}</option>
				{/if}
				{#each ['month', 'quarter', 'year', 'none'] as const as period (period)}
					<option value={period}>{s.vatPeriods[period]}</option>
				{/each}
			</NativeSelect>
			{@render vatProblem('vat_period')}
		</div>
		{#if reportsVat}
			<div class="flex flex-col gap-1.5">
				<Label for="company-vat-start">{s.vatStart}</Label>
				<Input
					id="company-vat-start"
					name="vat_start"
					class="w-36 font-mono"
					autocomplete="off"
					spellcheck="false"
					aria-invalid={vatProblems.vat_start ? 'true' : undefined}
					aria-describedby={vatProblems.vat_start
						? 'company-vat-start-error'
						: 'company-vat-start-help'}
					bind:value={vatStart}
				/>
				{@render vatProblem('vat_start')}
				<p id="company-vat-start-help" class="text-xs text-muted-foreground">{s.vatStartHelp}</p>
			</div>
			<div class="flex flex-col gap-1">
				<label class="flex items-center gap-2 text-sm font-medium">
					<input
						type="checkbox"
						name="vat_above_40_million"
						class="size-4"
						aria-describedby="company-vat-above-help"
						bind:checked={vatAbove}
					/>
					{s.vatAbove40Million}
				</label>
				<p id="company-vat-above-help" class="text-xs text-muted-foreground">
					{s.vatAbove40MillionHelp}
				</p>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="company-vat-settlement">{s.vatSettlementAccount}</Label>
				<div class="w-64">
					<AccountCombobox
						id="company-vat-settlement"
						accounts={selectable}
						emptyText={t.vouchers.noAccount}
						describedby={vatProblems.vat_settlement_account
							? 'company-vat-settlement-error'
							: 'company-vat-settlement-help'}
						invalid={!!vatProblems.vat_settlement_account}
						bind:value={vatSettlement}
					/>
				</div>
				{@render vatProblem('vat_settlement_account')}
				<p id="company-vat-settlement-help" class="text-xs text-muted-foreground">
					{s.vatAccountDefault('2650')}
				</p>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="company-vat-rounding">{s.vatRoundingAccount}</Label>
				<div class="w-64">
					<AccountCombobox
						id="company-vat-rounding"
						accounts={selectable}
						emptyText={t.vouchers.noAccount}
						describedby={vatProblems.vat_rounding_account
							? 'company-vat-rounding-error'
							: 'company-vat-rounding-help'}
						invalid={!!vatProblems.vat_rounding_account}
						bind:value={vatRounding}
					/>
				</div>
				{@render vatProblem('vat_rounding_account')}
				<p id="company-vat-rounding-help" class="text-xs text-muted-foreground">
					{s.vatAccountDefault('3740')}
				</p>
			</div>
		{/if}
	</fieldset>
{/snippet}

{#snippet vatProblem(field: string)}
	{#if vatProblems[field]}
		<p id="{vatFields[field]}-error" class="text-xs text-destructive">{vatProblems[field]}</p>
	{/if}
{/snippet}

<Dialog.Root bind:open={seriesOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{s.addSeries}</Dialog.Title>
			<Dialog.Description>{s.addSeriesBody}</Dialog.Description>
		</Dialog.Header>
		<form id="series-form" class="flex flex-col gap-4" novalidate onsubmit={addSeries}>
			<div class="flex flex-col gap-1.5">
				<Label for="series-code">{s.code} *</Label>
				<Input
					id="series-code"
					name="code"
					class="w-28 font-mono uppercase"
					required
					maxlength={8}
					autocomplete="off"
					spellcheck="false"
					aria-invalid={codeProblem ? 'true' : undefined}
					aria-describedby={codeProblem ? 'series-code-error' : undefined}
					bind:value={code}
					oninput={() => (codeProblem = '')}
				/>
				{#if codeProblem}
					<p id="series-code-error" class="text-xs text-destructive">{codeProblem}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="series-description">{s.description}</Label>
				<Input
					id="series-description"
					name="description"
					maxlength={200}
					bind:value={description}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="series-period">{s.numbering}</Label>
				<NativeSelect id="series-period" name="period_type" bind:value={periodType}>
					<option value="fiscal-year">{s.perYear}</option>
					<option value="continuous">{s.continuous}</option>
				</NativeSelect>
			</div>
			{#if seriesFailure}
				<Alert.Root variant="destructive">
					<Alert.Description>{seriesFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (seriesOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="series-form" disabled={saving}>{t.common.add}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
