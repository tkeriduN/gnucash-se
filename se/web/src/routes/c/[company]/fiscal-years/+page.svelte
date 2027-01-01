<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The fiscal years: the ones that are laid up and the ones that are only
worked out, a year to lay up or to make longer, the voucher for the
year's result, and the closing of a year.
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import UnpaidAtYearEnd from '#lib/components/app/unpaid-at-year-end.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { addDays, fiscalYearStart, isDate, isoDate, parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	type Year = Schemas['FiscalYear'];

	const t = $derived(i18n.t);
	const f = $derived(t.fiscalYears);
	const path = $derived({ params: { path: { company: params.company } } });
	const mayWrite = $derived(company.can('fiscal-years.write'));

	let years = $state<Year[]>([]);
	let failure = $state('');
	let loaded = $state(false);

	async function load() {
		try {
			years = (await unwrap(api.GET('/companies/{company}/fiscal-years', path))).items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			loaded = true;
		}
	}

	$effect(() => {
		void params.company;
		untrack(() => void load());
	});

	/* The years are closed in order: the earliest that is not closed is
	 * the one to close, once it has ended. */
	const toClose = $derived(years.find((year) => !year.closed));
	const hasEnded = (year: Year) => year.end < today();
	/* Only the last day of the latest year that is laid up can be moved. */
	const latestStored = $derived(years.findLast((year) => year.stored));

	async function focus(id: string) {
		await tick();
		document.getElementById(id)?.focus();
	}

	/* --- A year to lay up, or its last day to move ----------------------- */

	let yearOpen = $state(false);
	let yearChanges = $state<Year | null>(null);
	let start = $state('');
	let end = $state('');
	let startProblem = $state('');
	let endProblem = $state('');
	let yearFailure = $state('');
	let saving = $state(false);

	const yearAfter = (date: string) =>
		addDays(
			isoDate(Number(date.slice(0, 4)) + 1, Number(date.slice(5, 7)), Number(date.slice(8, 10))),
			-1
		);

	function openYear(year?: Year) {
		yearChanges = year?.stored ? year : null;
		if (year) {
			start = year.start;
			end = year.end;
		} else {
			// The year after the last one there is; the first is the one of today.
			const last = years.at(-1);
			start = last
				? addDays(last.end, 1)
				: fiscalYearStart(today(), company.info?.fiscal_year_start ?? '01-01');
			end = yearAfter(start);
		}
		startProblem = endProblem = yearFailure = '';
		yearOpen = true;
	}

	async function saveYear(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		yearFailure = '';
		start = parseDateInput(start, today()) ?? start;
		end = parseDateInput(end, start && isDate(start) ? start : today()) ?? end;
		startProblem = isDate(start) ? '' : t.posting.dateInvalid;
		endProblem = isDate(end) ? '' : t.posting.dateInvalid;
		if (startProblem) return focus('year-start');
		if (endProblem) return focus('year-end');
		saving = true;
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/fiscal-years', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { start, end }
				})
			);
			yearOpen = false;
			toast.success(f.saved(made.key, made.start, made.end));
			await Promise.all([load(), company.open(params.company)]);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'start') {
				startProblem = problem.message;
				await focus('year-start');
			} else if (problem.field === 'end') {
				endProblem = problem.message;
				await focus('year-end');
			} else yearFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* --- The voucher for the year's result ------------------------------- */

	let accounts = $state<Schemas['Account'][]>([]);
	const usable = $derived(accounts.filter((account) => !account.placeholder && !account.hidden));
	const resultAccounts = $derived(
		usable.filter((account) => account.type === 'income' || account.type === 'expense')
	);
	const equityAccounts = $derived(usable.filter((account) => account.type === 'equity'));

	let resultOpen = $state(false);
	let resultYear = $state<Year | null>(null);
	let resultAccount = $state('');
	let equityAccount = $state('');
	let resultText = $state('');
	let resultProblem = $state({ result: '', equity: '', text: '' });
	let resultFailure = $state('');
	let entered = $state<{ year: string; voucher: Schemas['Voucher'] } | null>(null);

	async function openResult(year: Year) {
		resultYear = year;
		resultText = f.resultText(year.key);
		resultProblem = { result: '', equity: '', text: '' };
		resultFailure = '';
		resultOpen = true;
		if (accounts.length === 0)
			try {
				accounts = (await unwrap(api.GET('/companies/{company}/accounts', path))).items;
			} catch (error) {
				resultFailure = describeFailure(error).message;
			}
	}

	async function saveResult(event: SubmitEvent) {
		event.preventDefault();
		if (saving || !resultYear) return;
		resultFailure = '';
		resultProblem = {
			result: resultAccount ? '' : f.accountMissing,
			equity: equityAccount ? '' : f.accountMissing,
			text: resultText.trim() ? '' : f.textMissing
		};
		if (resultProblem.result) return focus('result-account');
		if (resultProblem.equity) return focus('equity-account');
		if (resultProblem.text) return focus('result-text');
		saving = true;
		try {
			const voucher = await unwrap(
				api.POST('/companies/{company}/fiscal-years/{year}/result-voucher', {
					params: {
						path: { company: params.company, year: resultYear.key },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: {
						result_account: resultAccount,
						equity_account: equityAccount,
						text: resultText.trim()
					}
				})
			);
			entered = { year: resultYear.key, voucher };
			resultOpen = false;
			await focus('result-entered');
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'result_account') {
				resultProblem.result = problem.message;
				await focus('result-account');
			} else if (problem.field === 'equity_account') {
				resultProblem.equity = problem.message;
				await focus('equity-account');
			} else resultFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* --- Closing a year --------------------------------------------------- */

	let closeOpen = $state(false);
	let closeYear = $state<Year | null>(null);
	let closeFailure = $state('');
	/** Years with the cash method whose unpaid invoices are not entered. */
	let closeDue = $state<string[]>([]);

	async function openClose(year: Year) {
		closeYear = year;
		closeFailure = '';
		closeDue = [];
		closeOpen = true;
		try {
			const plan = await unwrap(
				api.GET('/companies/{company}/lock/plan', {
					params: { path: { company: params.company }, query: { date: year.end } }
				})
			);
			if (closeYear === year) closeDue = plan.cash_closings;
		} catch {
			// What stops the closing is told when it is tried.
		}
	}

	async function close() {
		if (saving || !closeYear) return;
		saving = true;
		try {
			const outcome = await unwrap(
				api.POST('/companies/{company}/fiscal-years/{year}/close', {
					params: { path: { company: params.company, year: closeYear.key } }
				})
			);
			closeOpen = false;
			entered = null;
			toast.success(f.closedNow(closeYear.key, outcome.posted));
			await Promise.all([load(), company.open(params.company)]);
		} catch (error) {
			closeFailure = describeFailure(error).message;
		} finally {
			saving = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['fiscal-years', 'lock', 'vouchers'],
		() => load()
	);
</script>

<svelte:head><title>{f.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h1 class="text-xl font-semibold">{f.title}</h1>
		{#if mayWrite && loaded && !failure}
			<Button type="button" onclick={() => openYear()}>{f.add}</Button>
		{/if}
	</div>
	<p class="text-sm text-muted-foreground">{f.intro}</p>

	{#if entered}
		<div id="result-entered" tabindex="-1" class="outline-none" role="status">
			<Alert.Root>
				<Alert.Title>{f.resultEntered(entered.year)}</Alert.Title>
				<Alert.Description>
					<p>
						{f.resultEnteredBody}
						<a
							class="underline underline-offset-4"
							href={resolve('/c/[company]/vouchers/[voucher]', {
								company: params.company,
								voucher: entered.voucher.id
							})}
						>
							{t.history.showVoucher}
						</a>
					</p>
				</Alert.Description>
			</Alert.Root>
		</div>
	{/if}

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if years.length === 0}
		<p class="text-sm text-muted-foreground">
			{f.none(company.info?.fiscal_year_start ?? '')}
		</p>
	{:else}
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{f.caption}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{f.year}</th>
						<th scope="col" class="px-3 py-2 font-medium">{f.first}</th>
						<th scope="col" class="px-3 py-2 font-medium">{f.last}</th>
						<th scope="col" class="px-3 py-2 font-medium">{f.status}</th>
						{#if mayWrite}
							<th scope="col" class="px-3 py-2 font-medium">
								<span class="sr-only">{f.actions}</span>
							</th>
						{/if}
					</tr>
				</thead>
				<tbody>
					{#each years as year (year.start)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-mono font-medium">{year.key}</th>
							<td class="px-3 py-2 font-mono">{year.start}</td>
							<td class="px-3 py-2 font-mono">{year.end}</td>
							<td class="px-3 py-2">
								{#if year.closed}
									<Badge>{f.closed}</Badge>
									{#if year.closed_by}
										<span class="text-muted-foreground">{f.closedBy(year.closed_by)}</span>
									{/if}
								{:else if year.stored}
									<Badge variant="secondary">{f.open}</Badge>
								{:else}
									<Badge variant="outline">{f.computed}</Badge>
								{/if}
							</td>
							{#if mayWrite}
								<td class="px-3 py-1.5">
									<div class="flex flex-wrap justify-end gap-2">
										{#if !year.stored}
											<Button
												type="button"
												variant="outline"
												size="sm"
												aria-label={f.layUpYear(year.key)}
												onclick={() => openYear(year)}
											>
												{f.layUp}
											</Button>
										{:else if !year.closed && year === latestStored}
											<Button
												type="button"
												variant="outline"
												size="sm"
												aria-label={f.changeYear(year.key)}
												onclick={() => openYear(year)}
											>
												{f.change}
											</Button>
										{/if}
										{#if !year.closed && hasEnded(year)}
											<Button
												type="button"
												variant="outline"
												size="sm"
												aria-label={f.resultYear(year.key)}
												onclick={() => openResult(year)}
											>
												{f.result}
											</Button>
										{/if}
										{#if year === toClose && hasEnded(year)}
											<Button
												type="button"
												size="sm"
												aria-label={f.closeYear(year.key)}
												onclick={() => openClose(year)}
											>
												{f.close}
											</Button>
										{/if}
									</div>
								</td>
							{/if}
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		{#if years.some((year) => !year.stored)}
			<p class="text-xs text-muted-foreground">{f.computedHelp}</p>
		{/if}
	{/if}
	{#if loaded && company.can('invoices.read')}
		<!-- Read again when a year has been laid up, changed or closed. -->
		{#key years}
			<UnpaidAtYearEnd companyId={params.company} ends={years.map((year) => year.end)} />
		{/key}
	{/if}
</div>

<Dialog.Root bind:open={yearOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{yearChanges ? f.changeYear(yearChanges.key) : f.add}</Dialog.Title>
			<Dialog.Description>{yearChanges ? f.changeBody : f.addBody}</Dialog.Description>
		</Dialog.Header>
		<form id="year-form" class="flex flex-col gap-4" novalidate onsubmit={saveYear}>
			<div class="flex flex-wrap gap-4">
				<div class="flex flex-col gap-1.5">
					<Label for="year-start">{f.first} *</Label>
					<Input
						id="year-start"
						name="start"
						class="w-36 font-mono"
						required
						readonly={!!yearChanges}
						autocomplete="off"
						spellcheck="false"
						aria-invalid={startProblem ? 'true' : undefined}
						aria-describedby={startProblem ? 'year-start-error' : undefined}
						bind:value={start}
						oninput={() => (startProblem = '')}
					/>
					{#if startProblem}
						<p id="year-start-error" class="text-xs text-destructive">{startProblem}</p>
					{/if}
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="year-end">{f.last} *</Label>
					<Input
						id="year-end"
						name="end"
						class="w-36 font-mono"
						required
						autocomplete="off"
						spellcheck="false"
						aria-invalid={endProblem ? 'true' : undefined}
						aria-describedby={endProblem ? 'year-end-error' : undefined}
						bind:value={end}
						oninput={() => (endProblem = '')}
					/>
					{#if endProblem}
						<p id="year-end-error" class="text-xs text-destructive">{endProblem}</p>
					{/if}
				</div>
			</div>
			{#if yearFailure}
				<Alert.Root variant="destructive">
					<Alert.Description>{yearFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (yearOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="year-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={resultOpen}>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{resultYear ? f.resultYear(resultYear.key) : ''}</Dialog.Title>
			<Dialog.Description>{f.resultBody}</Dialog.Description>
		</Dialog.Header>
		<form id="result-form" class="flex flex-col gap-4" novalidate onsubmit={saveResult}>
			<div class="flex flex-col gap-1.5">
				<Label id="result-account-label" for="result-account">{f.resultAccount} *</Label>
				<AccountCombobox
					id="result-account"
					class="w-full"
					accounts={resultAccounts}
					emptyText={t.vouchers.noAccount}
					labelledby="result-account-label"
					describedby={resultProblem.result ? 'result-account-error' : undefined}
					invalid={!!resultProblem.result}
					bind:value={resultAccount}
				/>
				{#if resultProblem.result}
					<p id="result-account-error" class="text-xs text-destructive">{resultProblem.result}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label id="equity-account-label" for="equity-account">{f.equityAccount} *</Label>
				<AccountCombobox
					id="equity-account"
					class="w-full"
					accounts={equityAccounts}
					emptyText={t.vouchers.noAccount}
					labelledby="equity-account-label"
					describedby={resultProblem.equity ? 'equity-account-error' : undefined}
					invalid={!!resultProblem.equity}
					bind:value={equityAccount}
				/>
				{#if resultProblem.equity}
					<p id="equity-account-error" class="text-xs text-destructive">{resultProblem.equity}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="result-text">{t.vouchers.text} *</Label>
				<Input
					id="result-text"
					name="text"
					required
					maxlength={1000}
					aria-invalid={resultProblem.text ? 'true' : undefined}
					aria-describedby={resultProblem.text ? 'result-text-error' : undefined}
					bind:value={resultText}
				/>
				{#if resultProblem.text}
					<p id="result-text-error" class="text-xs text-destructive">{resultProblem.text}</p>
				{/if}
			</div>
			{#if resultFailure}
				<Alert.Root variant="destructive">
					<Alert.Description>{resultFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (resultOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="result-form" disabled={saving}>{f.enterResult}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={closeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{closeYear ? f.closeTitle(closeYear.key) : ''}</Dialog.Title>
			<Dialog.Description>{closeYear ? f.closeBody(closeYear.end) : ''}</Dialog.Description>
		</Dialog.Header>
		{#if closeDue.length > 0}
			<Alert.Root role="alert">
				<Alert.Title>{t.cashMethod.stillDue(closeDue.join(', '))}</Alert.Title>
				<Alert.Description>{t.cashMethod.dueBody}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if closeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{closeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" autofocus onclick={() => (closeOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" disabled={saving} onclick={close}>{f.close}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
