<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The chart of accounts: what there is to enter vouchers on, with what
stands on each account so far this fiscal year.
-->
<script lang="ts">
	import PencilIcon from '@lucide/svelte/icons/pencil';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { fiscalYearStart, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { reportingCodeText } from '#lib/sie/import.js';
	import type { PageProps } from './$types';

	type Account = Schemas['Account'];
	type AccountType = Schemas['AccountType'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const a = $derived(t.accounts);
	const path = $derived({ params: { path: { company: params.company } } });
	const mayWrite = $derived(company.can('accounts.write'));
	const mayChangeChart = $derived(company.can('chart.change'));
	const types: AccountType[] = [
		'asset',
		'bank',
		'cash',
		'receivable',
		'payable',
		'liability',
		'equity',
		'income',
		'expense'
	];

	/* --- What is shown ------------------------------------------------ */

	let accounts = $state<Account[]>([]);
	let balances = $state<Record<string, string>>({});
	let loaded = $state(false);
	let failure = $state('');
	let search = $state('');
	let showHidden = $state(false);

	const period = $derived.by(() => {
		const to = today();
		return { from: fiscalYearStart(to, company.info?.fiscal_year_start ?? '01-01'), to };
	});

	const sorted = $derived(
		[...accounts].sort(
			(x, y) =>
				x.number.localeCompare(y.number, 'sv', { numeric: true }) ||
				x.name.localeCompare(y.name, 'sv')
		)
	);
	const visible = $derived.by(() => {
		const wanted = search.trim().toLocaleLowerCase('sv');
		return sorted.filter(
			(account) =>
				(showHidden || !account.hidden) &&
				(wanted === '' ||
					account.number.toLocaleLowerCase('sv').startsWith(wanted) ||
					account.name.toLocaleLowerCase('sv').includes(wanted))
		);
	});
	const anyHidden = $derived(accounts.some((account) => account.hidden));
	const byId = $derived(new Map(accounts.map((account) => [account.id, account])));

	function label(account: Account): string {
		return account.number ? `${account.number} ${account.name}` : account.name;
	}

	/** Read the chart and the balances again: after every change of our
	 *  own, and when someone else turned out to have changed something. */
	async function load() {
		try {
			const [chart, balance] = await Promise.all([
				unwrap(api.GET('/companies/{company}/accounts', path)),
				unwrap(
					api.GET('/companies/{company}/reports/trial-balance', {
						params: { path: { company: params.company }, query: period }
					})
				)
			]);
			accounts = chart.items;
			balances = Object.fromEntries(balance.rows.map((row) => [row.account, row.closing]));
			failure = '';
			// An empty chart can be filled from a template, by one who may.
			if (chart.items.length === 0 && mayWrite && templates.length === 0) {
				// The older editions are for companies that have them already.
				templates = (await unwrap(api.GET('/chart-templates'))).items.filter(
					(one) => one.begin_with
				);
				chosenTemplate = templates[0]?.id ?? '';
			}
		} catch (error) {
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		void load();
	});

	/* --- A whole chart from a template -------------------------------- */

	let templates = $state<Schemas['ChartTemplate'][]>([]);
	let chosenTemplate = $state('');
	let readingChart = $state(false);
	let chartFailure = $state('');

	async function readChart(event: SubmitEvent) {
		event.preventDefault();
		if (readingChart || !chosenTemplate) return;
		readingChart = true;
		chartFailure = '';
		try {
			const loaded = await unwrap(
				api.POST('/companies/{company}/chart', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { template: chosenTemplate }
				})
			);
			toast.success(a.chart.loaded(loaded.accounts));
			if (loaded.skipped.length > 0) toast.info(a.chart.skipped(loaded.skipped.join(', ')));
			await load();
		} catch (error) {
			chartFailure = describeFailure(error).message;
			// Someone else may have filled it in the meantime.
			await load();
		} finally {
			readingChart = false;
		}
	}

	/* --- The boxes of the VAT return ----------------------------------- */

	/* Those that an account can be given; read when the form is first
	 * opened. Without them the box that an account has is still shown. */
	let vatBoxes = $state<Schemas['VatBox'][]>([]);

	async function readVatBoxes() {
		if (vatBoxes.length > 0) return;
		try {
			const read = await unwrap(api.GET('/companies/{company}/vat/boxes', path));
			vatBoxes = read.items.filter((box) => box.for_accounts);
		} catch {
			// The rest of the form can be used as it is.
		}
	}

	/* --- Adding and changing ------------------------------------------ */

	type Form = {
		number: string;
		name: string;
		type: AccountType;
		currency: string;
		parent: string;
		description: string;
		placeholder: boolean;
		hidden: boolean;
		vat_box: string;
		reporting_code: string;
	};
	const empty: Form = {
		number: '',
		name: '',
		type: 'asset',
		currency: '',
		parent: '',
		description: '',
		placeholder: false,
		hidden: false,
		vat_box: '',
		reporting_code: ''
	};

	let formOpen = $state(false);
	let editing = $state<Account | null>(null);
	let form = $state<Form>({ ...empty });
	let errors = $state<Partial<Record<keyof Form, string>>>({});
	let formFailure = $state('');
	let saving = $state(false);

	function openForm(account: Account | null) {
		editing = account;
		form = account
			? {
					number: account.number,
					name: account.name,
					type: account.type === 'other' ? 'asset' : account.type,
					currency: account.currency,
					parent: account.parent ?? '',
					description: account.description ?? '',
					placeholder: account.placeholder,
					hidden: account.hidden,
					vat_box: account.vat_box ?? '',
					reporting_code: account.reporting_code ?? ''
				}
			: { ...empty };
		errors = {};
		formFailure = '';
		formOpen = true;
		void readVatBoxes();
	}

	/** An account cannot be placed under itself or under what is below it. */
	const possibleParents = $derived.by(() => {
		if (!editing) return sorted;
		// eslint-disable-next-line svelte/prefer-svelte-reactivity -- worked out here and thrown away
		const below = new Set([editing.id]);
		for (let grew = true; grew;) {
			grew = false;
			for (const account of accounts)
				if (account.parent && below.has(account.parent) && !below.has(account.id)) {
					below.add(account.id);
					grew = true;
				}
		}
		return sorted.filter((account) => !below.has(account.id));
	});

	async function focusFirstError() {
		await tick();
		document.querySelector<HTMLElement>('#account-form [aria-invalid="true"]')?.focus();
	}

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		errors = {};
		formFailure = '';
		if (form.name.trim() === '') {
			errors = { name: a.nameMissing };
			await focusFirstError();
			return;
		}
		saving = true;
		try {
			if (editing) {
				// Only what was changed is sent, from the version that was read.
				const change: Schemas['AccountChange'] = {};
				if (form.number !== editing.number) change.number = form.number;
				if (form.name !== editing.name) change.name = form.name;
				if (form.type !== editing.type) change.type = form.type;
				if (form.parent !== (editing.parent ?? '')) change.parent = form.parent;
				if (form.description !== (editing.description ?? '')) change.description = form.description;
				if (form.placeholder !== editing.placeholder) change.placeholder = form.placeholder;
				if (form.hidden !== editing.hidden) change.hidden = form.hidden;
				if (form.vat_box !== (editing.vat_box ?? '')) change.vat_box = form.vat_box;
				if (form.reporting_code.trim() !== (editing.reporting_code ?? ''))
					change.reporting_code = form.reporting_code.trim();
				if (Object.keys(change).length > 0)
					await unwrap(
						api.PATCH('/companies/{company}/accounts/{account}', {
							params: {
								path: { company: params.company, account: editing.id },
								header: { 'If-Match': `"${editing.etag}"` }
							},
							body: change
						})
					);
				toast.success(a.saved(form.number || form.name));
			} else {
				const account: Schemas['NewAccount'] = {
					name: form.name,
					type: form.type,
					placeholder: form.placeholder
				};
				if (form.number) account.number = form.number;
				if (form.currency) account.currency = form.currency.toUpperCase();
				if (form.parent) account.parent = form.parent;
				if (form.description) account.description = form.description;
				if (form.vat_box) account.vat_box = form.vat_box;
				if (form.reporting_code.trim()) account.reporting_code = form.reporting_code.trim();
				await unwrap(
					api.POST('/companies/{company}/accounts', {
						params: {
							path: { company: params.company },
							header: { 'Idempotency-Key': idempotencyKey() }
						},
						body: account
					})
				);
				toast.success(a.added(form.number || form.name));
			}
			formOpen = false;
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				// Someone else was first: show what is there now.
				formOpen = false;
				toast.error(problem.message);
				await load();
			} else if (problem.field && problem.field in form) {
				errors = { [problem.field]: problem.message };
				await focusFirstError();
			} else formFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* --- Removing ----------------------------------------------------- */

	let removing = $state<Account | null>(null);
	let removeOpen = $state(false);
	let removeFailure = $state('');

	function askRemove(account: Account) {
		removing = account;
		removeFailure = '';
		removeOpen = true;
	}

	async function remove() {
		if (!removing || saving) return;
		saving = true;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/accounts/{account}', {
					params: {
						path: { company: params.company, account: removing.id },
						header: { 'If-Match': `"${removing.etag}"` }
					}
				})
			);
			toast.success(a.removed(label(removing)));
			removeOpen = false;
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				removeOpen = false;
				toast.error(problem.message);
				await load();
			} else removeFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['accounts', 'vouchers', 'vat'],
		() => load()
	);
</script>

<svelte:head><title>{a.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<h1 class="text-xl font-semibold">{a.title}</h1>
		{#if mayWrite || mayChangeChart}
			<div class="flex flex-wrap gap-2">
				{#if mayChangeChart && accounts.length > 0}
					<Button
						variant="outline"
						href={resolve('/c/[company]/accounts/edition', { company: params.company })}
					>
						{a.updateChart}
					</Button>
				{/if}
				{#if mayWrite && accounts.length > 0}
					<Button
						variant="outline"
						href={resolve('/c/[company]/accounts/vat-boxes', { company: params.company })}
					>
						{a.reviewVatBoxes}
					</Button>
					<Button
						variant="outline"
						href={resolve('/c/[company]/accounts/sru-codes', { company: params.company })}
					>
						{a.reviewSruCodes}
					</Button>
				{/if}
				{#if mayWrite}
					<Button onclick={() => openForm(null)}>
						<PlusIcon aria-hidden="true" />
						{a.add}
					</Button>
				{/if}
			</div>
		{/if}
	</div>

	<search class="flex flex-wrap items-end gap-4">
		<div class="flex flex-col gap-1.5">
			<Label for="account-search">{a.search}</Label>
			<Input
				id="account-search"
				type="search"
				class="w-64"
				placeholder={a.searchPlaceholder}
				autocomplete="off"
				spellcheck="false"
				bind:value={search}
			/>
		</div>
		{#if anyHidden}
			<label class="flex h-8 items-center gap-2 text-sm">
				<input type="checkbox" class="size-4" bind:checked={showHidden} />
				{a.showHidden}
			</label>
		{/if}
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? a.count(visible.length, accounts.length) : ''}
		</p>
	</search>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if accounts.length === 0 && !failure && mayWrite && templates.length > 0}
		<form
			class="flex max-w-2xl flex-col gap-4 rounded-lg border p-4"
			aria-labelledby="chart-title"
			onsubmit={readChart}
		>
			<h2 id="chart-title" class="text-base font-semibold">{a.chart.title}</h2>
			<p class="text-sm text-muted-foreground">{a.chart.intro}</p>
			{#if chartFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{chartFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			<fieldset class="flex flex-col gap-3">
				<legend class="mb-2 text-sm font-medium">{a.chart.legend}</legend>
				{#each templates as template (template.id)}
					<div class="flex items-start gap-2">
						<input
							type="radio"
							id="chart-{template.id}"
							name="template"
							class="mt-1 size-4"
							value={template.id}
							aria-describedby={template.description ? `chart-${template.id}-help` : undefined}
							bind:group={chosenTemplate}
						/>
						<div class="flex flex-col">
							<label for="chart-{template.id}" class="text-sm font-medium">{template.title}</label>
							{#if template.description}
								<p id="chart-{template.id}-help" class="text-xs text-muted-foreground">
									{template.description}
								</p>
							{/if}
						</div>
					</div>
				{/each}
			</fieldset>
			<div class="flex items-center gap-3">
				<Button type="submit" disabled={readingChart}>{a.chart.load}</Button>
				<p class="text-sm text-muted-foreground" role="status">
					{readingChart ? a.chart.loading : ''}
				</p>
			</div>
		</form>
	{:else if accounts.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{a.empty}</p>
	{:else if visible.length === 0}
		<p class="text-sm text-muted-foreground">{a.noMatch}</p>
	{:else}
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="accounts-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="accounts-caption" class="sr-only">
					{a.caption(period.from, period.to)}
				</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-24">{a.number}</Table.Head>
						<Table.Head scope="col">{a.name}</Table.Head>
						<Table.Head scope="col" class="w-44">{a.type}</Table.Head>
						<Table.Head scope="col" class="w-20">{a.currency}</Table.Head>
						<Table.Head scope="col" class="w-24">{a.vatBox}</Table.Head>
						<Table.Head scope="col" class="w-24">{a.reportingCodeShort}</Table.Head>
						<Table.Head scope="col" class="amount w-40">{a.balance}</Table.Head>
						{#if mayWrite}
							<Table.Head scope="col" class="w-20">
								<span class="sr-only">{a.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each visible as account (account.id)}
						<Table.Row class={account.hidden ? 'text-muted-foreground' : ''}>
							<Table.Cell class="font-mono">{account.number}</Table.Cell>
							<Table.Cell class={account.placeholder ? 'font-semibold' : ''}>
								<span class="flex flex-wrap items-center gap-2">
									{account.name}
									{#if account.placeholder}<Badge variant="outline">{a.headingBadge}</Badge>{/if}
									{#if account.hidden}<Badge variant="secondary">{a.hiddenBadge}</Badge>{/if}
									{#if account.left_chart}
										<Badge variant="outline">{a.leftChartBadge(account.left_chart)}</Badge>
									{/if}
								</span>
								{#if account.replaced_by && byId.has(account.replaced_by)}
									<span class="block text-xs text-muted-foreground">
										{a.replacedBy(label(byId.get(account.replaced_by)!))}
									</span>
								{/if}
								{#each account.earlier_names ?? [] as earlier (earlier.until)}
									<span class="block text-xs text-muted-foreground">
										{a.earlierName(earlier.name, earlier.until)}
									</span>
								{/each}
							</Table.Cell>
							<Table.Cell>{a.types[account.type]}</Table.Cell>
							<Table.Cell>{account.currency}</Table.Cell>
							<Table.Cell class="font-mono">{account.vat_box ?? ''}</Table.Cell>
							<Table.Cell class="font-mono">{reportingCodeText(account.reporting_code)}</Table.Cell>
							<Table.Cell class="amount">
								{#if !account.placeholder}
									{formatApi(balances[account.id] ?? '0', { language: i18n.language })}
								{/if}
							</Table.Cell>
							{#if mayWrite}
								<Table.Cell class="py-0">
									<span class="flex justify-end gap-1">
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={a.edit(label(account))}
											onclick={() => openForm(account)}
										>
											<PencilIcon aria-hidden="true" />
										</Button>
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={a.remove(label(account))}
											onclick={() => askRemove(account)}
										>
											<Trash2Icon aria-hidden="true" />
										</Button>
									</span>
								</Table.Cell>
							{/if}
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
	{/if}
</div>

<Dialog.Root bind:open={formOpen}>
	<!-- Higher than a low screen: then it scrolls inside itself. -->
	<Dialog.Content class="max-h-[calc(100dvh-2rem)] overflow-y-auto sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{editing ? a.editTitle(label(editing)) : a.addTitle}</Dialog.Title>
			<Dialog.Description>{a.formDescription}</Dialog.Description>
		</Dialog.Header>
		<form id="account-form" class="grid gap-4 sm:grid-cols-2" novalidate onsubmit={save}>
			{#if formFailure}
				<Alert.Root variant="destructive" class="sm:col-span-2" role="alert">
					<Alert.Description>{formFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div class="flex flex-col gap-1.5">
				<Label for="account-number">{a.number}</Label>
				<Input
					id="account-number"
					name="number"
					class="font-mono"
					inputmode="numeric"
					autocomplete="off"
					spellcheck="false"
					maxlength={20}
					aria-invalid={errors.number ? 'true' : undefined}
					aria-describedby={errors.number ? 'account-number-error' : 'account-number-help'}
					bind:value={form.number}
				/>
				{#if errors.number}
					<p id="account-number-error" class="text-xs text-destructive">{errors.number}</p>
				{:else}
					<p id="account-number-help" class="text-xs text-muted-foreground">{a.numberHelp}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="account-name">{a.name} *</Label>
				<Input
					id="account-name"
					name="name"
					required
					autocomplete="off"
					maxlength={200}
					aria-invalid={errors.name ? 'true' : undefined}
					aria-describedby={errors.name ? 'account-name-error' : undefined}
					bind:value={form.name}
				/>
				{#if errors.name}
					<p id="account-name-error" class="text-xs text-destructive">{errors.name}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="account-type">{a.type} *</Label>
				<NativeSelect
					id="account-type"
					name="type"
					required
					aria-invalid={errors.type ? 'true' : undefined}
					aria-describedby={errors.type ? 'account-type-error' : undefined}
					bind:value={form.type}
				>
					{#each types as type (type)}
						<option value={type}>{a.types[type]}</option>
					{/each}
				</NativeSelect>
				{#if errors.type}
					<p id="account-type-error" class="text-xs text-destructive">{errors.type}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="account-currency">{a.currency}</Label>
				<Input
					id="account-currency"
					name="currency"
					class="uppercase"
					autocomplete="off"
					spellcheck="false"
					maxlength={3}
					placeholder={company.info?.currency}
					disabled={editing !== null}
					aria-invalid={errors.currency ? 'true' : undefined}
					aria-describedby={errors.currency ? 'account-currency-error' : 'account-currency-help'}
					bind:value={form.currency}
				/>
				{#if errors.currency}
					<p id="account-currency-error" class="text-xs text-destructive">{errors.currency}</p>
				{:else}
					<p id="account-currency-help" class="text-xs text-muted-foreground">{a.currencyHelp}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5 sm:col-span-2">
				<Label for="account-parent">{a.parent}</Label>
				<NativeSelect
					id="account-parent"
					name="parent"
					aria-invalid={errors.parent ? 'true' : undefined}
					aria-describedby={errors.parent ? 'account-parent-error' : undefined}
					bind:value={form.parent}
				>
					<option value="">{a.noParent}</option>
					{#each possibleParents as account (account.id)}
						<option value={account.id}>{label(account)}</option>
					{/each}
				</NativeSelect>
				{#if errors.parent}
					<p id="account-parent-error" class="text-xs text-destructive">{errors.parent}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5 sm:col-span-2">
				<Label for="account-vat-box">{a.vatBox}</Label>
				<NativeSelect
					id="account-vat-box"
					name="vat_box"
					aria-invalid={errors.vat_box ? 'true' : undefined}
					aria-describedby={errors.vat_box ? 'account-vat-box-error' : 'account-vat-box-help'}
					bind:value={form.vat_box}
				>
					<option value="">{a.noVatBox}</option>
					{#each vatBoxes as box (box.number)}
						<option value={box.number}>{box.number} – {box.title}</option>
					{/each}
					{#if form.vat_box && !vatBoxes.some((box) => box.number === form.vat_box)}
						<option value={form.vat_box}>{form.vat_box}</option>
					{/if}
				</NativeSelect>
				{#if errors.vat_box}
					<p id="account-vat-box-error" class="text-xs text-destructive">{errors.vat_box}</p>
				{:else}
					<p id="account-vat-box-help" class="text-xs text-muted-foreground">{a.vatBoxHelp}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5 sm:col-span-2">
				<Label for="account-reporting-code">{a.reportingCode}</Label>
				<Input
					id="account-reporting-code"
					name="reporting_code"
					class="font-mono"
					autocomplete="off"
					spellcheck="false"
					maxlength={100}
					aria-invalid={errors.reporting_code ? 'true' : undefined}
					aria-describedby={errors.reporting_code
						? 'account-reporting-code-error'
						: 'account-reporting-code-help'}
					bind:value={form.reporting_code}
					oninput={() => (errors.reporting_code = '')}
				/>
				{#if errors.reporting_code}
					<p id="account-reporting-code-error" class="text-xs text-destructive">
						{errors.reporting_code}
					</p>
				{:else}
					<p id="account-reporting-code-help" class="text-xs text-muted-foreground">
						{a.reportingCodeHelp}
					</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5 sm:col-span-2">
				<Label for="account-description">{a.description}</Label>
				<Input
					id="account-description"
					name="description"
					autocomplete="off"
					maxlength={1000}
					bind:value={form.description}
				/>
			</div>
			<div class="flex flex-col gap-1">
				<label class="flex items-center gap-2 text-sm font-medium">
					<input
						type="checkbox"
						name="placeholder"
						class="size-4"
						aria-describedby="account-placeholder-help"
						bind:checked={form.placeholder}
					/>
					{a.placeholder}
				</label>
				<p id="account-placeholder-help" class="text-xs text-muted-foreground">
					{a.placeholderHelp}
				</p>
			</div>
			{#if editing}
				<div class="flex flex-col gap-1">
					<label class="flex items-center gap-2 text-sm font-medium">
						<input
							type="checkbox"
							name="hidden"
							class="size-4"
							aria-describedby="account-hidden-help"
							bind:checked={form.hidden}
						/>
						{a.hidden}
					</label>
					<p id="account-hidden-help" class="text-xs text-muted-foreground">{a.hiddenHelp}</p>
				</div>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (formOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="account-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{removing ? a.removeTitle(label(removing)) : ''}</Dialog.Title>
			<Dialog.Description>{a.removeBody}</Dialog.Description>
		</Dialog.Header>
		{#if removeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{removeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removeOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={saving} onclick={remove}>
				{t.common.remove}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
