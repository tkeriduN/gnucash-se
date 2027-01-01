<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The rows of the tax form for a fiscal year, with the accounts behind each
field, what is in the way, and the files: INFO.SRU and BLANKETTER.SRU are
made of what is shown, and what they say is kept. Nothing is sent to
Skatteverket: the files are uploaded there, where the rest of the return
is filled in and signed. Design 18.
-->
<script lang="ts">
	import DownloadIcon from '@lucide/svelte/icons/download';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteURLSearchParams } from 'svelte/reactivity';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, idempotencyKey, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ReportOutput from '#lib/components/app/report-output.svelte';
	import SruState from '#lib/components/app/sru-state.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import { writeQuery } from '#lib/reports/period.js';
	import {
		blockName,
		byPart,
		fileAddress,
		lastFiling,
		type SruFiling,
		type SruStatement
	} from '#lib/sru/statement.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.sru);
	const m = $derived(s.make);
	const to = $derived({ company: params.company });
	const list = $derived(resolve('/c/[company]/sru', { company: params.company }));
	const mayMake = $derived(company.can('sru.file'));

	/* What is shown is in the address, as for the other reports. */
	const accounts = $derived(page.url.searchParams.get('accounts') !== '0');
	const all = $derived(page.url.searchParams.get('fields') === 'all');

	function set(name: string, value: string) {
		const query = new SvelteURLSearchParams(page.url.searchParams.toString());
		if (value) query.set(name, value);
		else query.delete(name);
		const text = query.toString();
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(page.url.pathname + (text ? `?${text}` : ''), { replace: true, reset: false });
	}

	let statement = $state<SruStatement | null>(null);
	let failure = $state('');
	let asked = 0;

	async function load() {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/sru/years/{year}', {
					params: { path: { company: params.company, year: params.year } }
				})
			);
			if (mine !== asked) return;
			statement = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void [params.company, params.year];
		untrack(() => {
			statement = null;
			done = null;
			void load();
		});
	});

	const days = $derived(statement ? `${statement.start} – ${statement.end}` : '');
	const title = $derived(statement ? s.statementTitle(days) : s.title);
	const block = $derived(statement?.form ? blockName(statement.form, statement.period) : '');
	const parts = $derived(statement ? byPart(statement.rows, all) : []);
	const stops = $derived((statement?.findings ?? []).filter((one) => one.stops));
	const notes = $derived((statement?.findings ?? []).filter((one) => !one.stops));
	const last = $derived(statement ? lastFiling(statement) : undefined);
	const ended = $derived(statement ? statement.end < today() : false);

	const exact = (text: string) => formatApi(text, { language: i18n.language });
	const whole = (amount: number) =>
		formatApi(String(amount), { language: i18n.language, decimals: 0 });
	const ledgerOf = (account: string) =>
		statement
			? resolve('/c/[company]/reports/ledger', to) +
				writeQuery({ from: statement.start, to: statement.end, drafts: false }, { account })
			: '';

	/* --- Making the files ------------------------------------------------ */

	let confirmOpen = $state(false);
	let making = $state(false);
	let makeFailure = $state('');
	/** The files that were just made here, to say what comes next. */
	let done = $state<SruFiling | null>(null);

	async function make() {
		if (!statement || making) return;
		making = true;
		makeFailure = '';
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/sru/years/{year}/filings', {
					params: {
						path: { company: params.company, year: params.year },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { statement_etag: statement.etag }
				})
			);
			confirmOpen = false;
			done = made;
			await load();
			await tick();
			document.getElementById('sru-done')?.focus();
		} catch (error) {
			const problem = describeFailure(error);
			confirmOpen = false;
			if (problem.conflict) {
				// Something was entered or changed since the rows were shown.
				toast.error(m.changedMeanwhile);
			} else makeFailure = problem.message;
			await load();
		} finally {
			making = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['sru', 'accounts', 'vouchers'],
		() => load()
	);
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-6">
	<div class="flex flex-col gap-2">
		<p>
			<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{s.backToList}</a>
		</p>
		<div class="flex flex-wrap items-center gap-3">
			<h1 class="text-xl font-semibold">{title}</h1>
			{#if statement}<SruState state={statement.state} {ended} />{/if}
		</div>
		{#if statement?.form}
			<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
				<dt class="text-muted-foreground">{s.form}</dt>
				<dd>{s.forms[statement.form]}</dd>
				<dt class="text-muted-foreground">{s.period}</dt>
				<dd class="font-mono">{statement.period}</dd>
				{#if statement.result !== undefined}
					<dt class="text-muted-foreground">{s.result}</dt>
					<dd class="amount justify-self-start">{exact(statement.result)}</dd>
				{/if}
			</dl>
		{/if}
	</div>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if done}
		<Alert.Root id="sru-done" role="status" tabindex={-1} class="outline-none">
			<Alert.Title>{m.done(done.number)}</Alert.Title>
			<Alert.Description class="flex flex-col items-start gap-2">
				<p>{m.nextStep[done.form]}</p>
				{@render files(done, true)}
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !statement}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if !statement.form}
		<Alert.Root role="note">
			<Alert.Title>{s.noFormTitle}</Alert.Title>
			<Alert.Description>
				{company.can('company.write') ? s.noForm : s.noFormAsk}
				{#if company.can('company.write')}
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a place in the page -->
					<a
						class="font-medium text-primary underline underline-offset-4"
						href={resolve('/c/[company]/settings', to) + '#settings-legal-form'}
					>
						{s.toSettings}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				{/if}
			</Alert.Description>
		</Alert.Root>
	{:else}
		<section class="flex flex-col gap-3" aria-label={s.rowsCaption(days)}>
			<search class="flex flex-wrap items-center gap-4" aria-label={t.reports.controls}>
				<label class="flex h-8 items-center gap-2 text-sm">
					<input
						type="checkbox"
						class="size-4"
						checked={accounts}
						onchange={(event) => set('accounts', event.currentTarget.checked ? '' : '0')}
					/>
					{t.reports.statements.showAccounts}
				</label>
				<label class="flex h-8 items-center gap-2 text-sm">
					<input
						type="checkbox"
						class="size-4"
						checked={all}
						onchange={(event) => set('fields', event.currentTarget.checked ? 'all' : '')}
					/>
					{s.allFields}
				</label>
				<ReportOutput
					companyId={params.company}
					address={pdfAddress(
						`/sru/years/${encodeURIComponent(params.year)}`,
						{ accounts: accounts ? undefined : false },
						i18n.language
					)}
					{title}
					period={days}
				/>
			</search>

			{#if parts.length === 0}
				<p class="text-sm" role="status">{s.noRows}</p>
			{:else}
				<!-- A wide table scrolls inside its own frame, and the keyboard has
				     to be able to reach that frame to scroll it. -->
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="sru-rows-caption"
					tabindex="0"
				>
					<table class="w-full text-sm sm:min-w-[42rem]">
						<caption id="sru-rows-caption" class="sr-only">{s.rowsCaption(days)}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="w-14 px-2 py-2 font-medium">{s.field}</th>
								<th scope="col" class="w-12 px-2 py-2 font-medium">{s.row}</th>
								<th scope="col" class="px-2 py-2 font-medium">{s.item}</th>
								<th scope="col" class="amount px-2 py-2 font-medium sm:w-40">{s.amount}</th>
								<th scope="col" class="amount px-2 py-2 font-medium sm:w-36">
									{s.filed}
									<span class="block font-normal">{s.filedHelp}</span>
								</th>
							</tr>
						</thead>
						{#each parts as part (part.part)}
							<tbody>
								<tr class="border-b bg-muted/25">
									<th scope="rowgroup" colspan="5" class="px-2 py-1 text-left font-semibold">
										{s.parts[part.part]}
									</th>
								</tr>
								{#each part.rows as row (row.code)}
									<tr class="border-b" data-field={row.code}>
										<td class="px-2 py-1 font-mono">{row.code}</td>
										<td class="px-2 py-1 whitespace-nowrap">{row.row}</td>
										<th scope="row" class="px-2 py-1 text-left font-medium">
											{row.title}
											{#if row.sign}
												<span class="font-normal text-muted-foreground">
													({row.sign === '-' ? '−' : '+'})
												</span>
											{/if}
											{#if row.result_added !== undefined}
												<span class="block text-xs font-normal text-muted-foreground">
													{s.resultAdded(exact(row.result_added))}
												</span>
											{/if}
										</th>
										<td class="amount px-2 py-1">{exact(row.exact)}</td>
										<td class="amount px-2 py-1">{whole(row.amount)}</td>
									</tr>
									{#if accounts}
										{#each row.accounts as account (account.id)}
											<tr class="border-b text-muted-foreground" data-account={account.number}>
												<td></td>
												<td></td>
												<th scope="row" class="py-1 pr-2 pl-2 text-left font-normal sm:pl-6">
													<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in ledgerOf -->
													<a
														class="inline-flex min-h-6 items-center gap-1 underline-offset-2 hover:underline"
														href={ledgerOf(account.id)}
														aria-label={t.reports.trialBalance.openLedger(
															`${account.number} ${account.name}`.trim()
														)}
													>
														<span class="font-mono">{account.number}</span>
														{account.name}
													</a>
													<!-- eslint-enable svelte/no-navigation-without-resolve -->
												</th>
												<td class="amount px-2 py-1">{exact(account.amount)}</td>
												<td></td>
											</tr>
										{/each}
									{/if}
								{/each}
							</tbody>
						{/each}
					</table>
				</div>
				<p class="text-xs text-muted-foreground">{s.rowsHelp(block)}</p>
			{/if}
		</section>

		{#if notes.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="sru-notes">
				<h2 id="sru-notes" class="text-base font-semibold">{s.notesTitle}</h2>
				{@render findings(notes)}
			</section>
		{/if}

		<section class="flex flex-col gap-3" aria-labelledby="sru-make">
			<h2 id="sru-make" class="text-base font-semibold">
				{statement.state === 'changed' ? m.again : m.title}
			</h2>
			{#if statement.state === 'filed'}
				<p class="text-sm text-muted-foreground">{m.unchanged}</p>
			{:else}
				<p class="text-sm text-muted-foreground">
					{statement.state === 'changed' ? m.changed : m.intro}
				</p>
				{#if stops.length > 0}
					<Alert.Root variant="destructive" role="note">
						<Alert.Title>{s.stopsTitle}</Alert.Title>
						<Alert.Description>{@render findings(stops)}</Alert.Description>
					</Alert.Root>
				{/if}
				{#if makeFailure}
					<Alert.Root variant="destructive" role="alert">
						<Alert.Description>{makeFailure}</Alert.Description>
					</Alert.Root>
				{/if}
				{#if !statement.stopped && mayMake}
					<div>
						<Button type="button" onclick={() => (confirmOpen = true)}>{m.open}</Button>
					</div>
				{:else if !statement.stopped}
					<p class="text-sm">{m.notAllowed}</p>
				{/if}
			{/if}
		</section>

		{#if statement.filings.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="sru-filings">
				<h2 id="sru-filings" class="text-base font-semibold">{s.filingsTitle}</h2>
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="sru-filings-caption"
					tabindex="0"
				>
					<table class="w-full min-w-[40rem] text-sm">
						<caption id="sru-filings-caption" class="sr-only">{s.filingsCaption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-2 font-medium">{s.filingNumber}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.madeAt}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.madeBy}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.form}</th>
								<th scope="col" class="amount px-3 py-2 font-medium">{s.result}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.files}</th>
							</tr>
						</thead>
						<tbody>
							{#each statement.filings as one (one.number)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-2 text-left font-medium whitespace-nowrap">
										{one.number}
										{#if one !== last}
											<Badge variant="outline" class="ml-2">{s.replaced}</Badge>
										{/if}
									</th>
									<td class="px-3 py-2 font-mono whitespace-nowrap">{localMoment(one.made_at)}</td>
									<td class="px-3 py-2">{one.made_by ?? ''}</td>
									<td class="px-3 py-2 font-mono whitespace-nowrap">
										{blockName(one.form, one.period)}
									</td>
									<td class="amount px-3 py-2">{exact(one.result)}</td>
									<td class="px-3 py-2">{@render files(one, false)}</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
				<p class="text-xs text-muted-foreground">{s.filingsHelp}</p>
			</section>
		{/if}
	{/if}
</div>

{#snippet findings(items: SruStatement['findings'])}
	<ul class="flex list-inside list-disc flex-col gap-1 text-sm">
		{#each items as one, index (index)}
			<li data-finding={one.id}>
				{one.text}
				{#if one.amount !== undefined}
					<span class="amount">{exact(one.amount)}</span>
				{/if}
				{#if one.fields.length > 0}
					<span class="text-muted-foreground">{s.findingFields(one.fields.join(', '))}</span>
				{/if}
				{#if one.accounts.length > 0}
					<span class="text-muted-foreground">{s.findingAccounts(one.accounts.join(', '))}</span>
				{/if}
				{#if one.id === 'sru.account-without-code' && company.can('accounts.write')}
					<a
						class="underline underline-offset-4"
						href={resolve('/c/[company]/accounts/sru-codes', to)}
					>
						{s.seeSuggestions}
					</a>
				{/if}
			</li>
		{/each}
	</ul>
{/snippet}

{#snippet files(filing: SruFiling, large: boolean)}
	<div class="flex flex-wrap items-center gap-x-4 gap-y-1">
		{#each filing.files as file (file.name)}
			<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API -->
			{#if large}
				<Button
					class="no-underline!"
					variant={file.name === 'BLANKETTER.SRU' ? 'default' : 'outline'}
					href={fileAddress(params.company, filing.number, file.name)}
					download={file.name}
					data-sveltekit-reload
				>
					<DownloadIcon aria-hidden="true" />
					{file.name}
				</Button>
			{:else}
				<a
					class="font-mono text-primary underline underline-offset-4"
					href={fileAddress(params.company, filing.number, file.name)}
					download={file.name}
					data-sveltekit-reload
					title="SHA-256: {file.sha256}"
					aria-label={s.getFileOf(file.name, filing.number)}
				>
					{file.name}
				</a>
			{/if}
			<!-- eslint-enable svelte/no-navigation-without-resolve -->
		{/each}
	</div>
{/snippet}

<Dialog.Root bind:open={confirmOpen}>
	<Dialog.Content class="max-h-[calc(100dvh-2rem)] overflow-y-auto sm:max-w-xl">
		<Dialog.Header>
			<Dialog.Title>{m.confirmTitle(days)}</Dialog.Title>
			<Dialog.Description>{m.confirmBody}</Dialog.Description>
		</Dialog.Header>
		{#if statement?.form}
			<div class="flex flex-col gap-3 text-sm">
				<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1">
					<dt class="text-muted-foreground">{m.block}</dt>
					<dd class="font-mono">{block}</dd>
					{#if statement.result !== undefined}
						<dt class="text-muted-foreground">{s.result}</dt>
						<dd class="amount justify-self-start">{exact(statement.result)}</dd>
					{/if}
				</dl>
				{#if notes.length > 0}
					<p>{m.withNotes(notes.length)}</p>
				{/if}
				<p class="text-muted-foreground">{m.notSent}</p>
			</div>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (confirmOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" disabled={making} onclick={make}>{m.confirm}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
