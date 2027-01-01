<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The import of SIE files. A file is chosen and checked: the page shows what
is in it, whether the balances agree, what would be made of it and what there is
to decide. It is imported as it was shown, or not at all. Several files, the
years of a company, are taken one after the other. Below are the imports made
before.
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, ApiError, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import SieChooser from '#lib/components/app/sie-chooser.svelte';
	import SieFindings from '#lib/components/app/sie-findings.svelte';
	import SieLeft from '#lib/components/app/sie-left.svelte';
	import SieQueue from '#lib/components/app/sie-queue.svelte';
	import SieVerdict from '#lib/components/app/sie-verdict.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment, parseDateInput, today } from '#lib/dates.js';
	import { contentAddress, formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatApi } from '#lib/money.js';
	import {
		checkSie,
		choicesOf,
		detailOf,
		findingsTable,
		formOf,
		groupsOf,
		importSie,
		isChanged,
		type Choices,
		type Form,
		type SieCheck,
		type SieImport
	} from '#lib/sie/import.js';
	import { glance, lineUp, nextOf, type Entry } from '#lib/sie/queue.js';
	import { session } from '#lib/session.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.sie);
	const to = $derived({ company: params.company });
	const mayImport = $derived(company.can('posting.lock'));
	const show = (amount: string) => formatApi(amount, { language: i18n.language });
	const encodings = ['cp437', 'utf-8', 'windows-1252'] as const;

	/* --- What was imported before ---------------------------------------- */

	let imports = $state<SieImport[] | null>(null);
	let listFailure = $state('');
	let series = $state<Schemas['Series'][]>([]);

	async function loadImports(id: string) {
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/sie/imports', { params: { path: { company: id } } })
			);
			if (id !== params.company) return;
			imports = read.items.toSorted((a, b) => b.number - a.number);
			listFailure = '';
		} catch (error) {
			listFailure = describeFailure(error).message;
		}
	}

	$effect(() => {
		const id = params.company;
		untrack(() => {
			forget();
			queue = [];
			imports = null;
			made = [];
			void loadImports(id);
			unwrap(api.GET('/companies/{company}/series', { params: { path: { company: id } } })).then(
				(read) => (series = read.items),
				() => (series = [])
			);
		});
	});

	/* --- Checking a file ------------------------------------------------- */

	let name = $state('');
	/* Read into memory: what is imported is then what was checked, also when
	 * the file is written again in between. */
	let file = $state.raw<Blob | null>(null);
	let check = $state.raw<SieCheck | null>(null);
	let chosen = $state.raw<Choices>({});
	let form = $state<Form | null>(null);
	let checking = $state(false);
	let failure = $state('');
	let dateProblem = $state('');
	let confirmed = $state(false);
	let confirmMissing = $state(false);
	/** The same for as long as the same thing is asked for. */
	let key = '';
	let asked = 0;

	const changed = $derived(check !== null && form !== null && isChanged(form, check, chosen));

	function forget() {
		++asked;
		name = failure = '';
		file = check = form = null;
		chosen = {};
		checking = false;
	}

	async function take(files: File[]) {
		forget();
		queue = [];
		made = [];
		if (files.length > 1) return takeSeveral(files);
		const [first] = files;
		const limit = company.server?.max_document_size;
		if (limit && first.size > limit)
			return void (failure = s.tooLarge(formatSize(limit, i18n.language)));
		name = first.name;
		const mine = asked;
		try {
			const content = new Blob([await first.arrayBuffer()]);
			if (mine !== asked) return;
			file = content;
		} catch {
			if (mine === asked) failure = i18n.error('document.file-unreadable');
			return;
		}
		await look({});
	}

	/* --- Several files, one after the other ------------------------------ */

	let queue = $state.raw<Entry[]>([]);
	const settle = (key: number, change: Partial<Entry>) =>
		(queue = queue.map((one) => (one.key === key ? { ...one, ...change } : one)));

	async function takeSeveral(files: File[]) {
		const mine = asked;
		const limit = company.server?.max_document_size;
		const entries: Entry[] = [];
		for (const [key, one] of files.entries()) {
			const entry: Entry = {
				key,
				name: one.name,
				file: one,
				books: false,
				state: 'left-out',
				reason: 'too-large'
			};
			if (!limit || one.size <= limit) {
				try {
					const content = await one.arrayBuffer();
					Object.assign(entry, glance(content), {
						file: new Blob([content]),
						state: 'waiting',
						reason: undefined
					});
				} catch {
					entry.reason = 'unreadable';
				}
			}
			entries.push(entry);
		}
		if (mine !== asked) return;
		queue = lineUp(entries, company.info?.organisation_number);
		if (nextOf(queue)) await takeNext({});
		else failure = s.queue.none;
	}

	/** The next file in turn, with what was chosen for the one before. */
	async function takeNext(choices: Choices) {
		const next = nextOf(queue);
		if (!next) return;
		settle(next.key, { state: 'current' });
		name = next.name;
		file = next.file;
		await look(choices);
	}

	async function look(choices: Choices) {
		if (!file) return;
		const mine = ++asked;
		checking = true;
		failure = dateProblem = '';
		try {
			const found = await checkSie(params.company, file, choices);
			if (mine !== asked) return;
			check = found;
			chosen = choices;
			form = formOf(found, choices);
			confirmed = confirmMissing = false;
			key = idempotencyKey();
			await tick();
			document.getElementById('sie-review')?.focus();
		} catch (error) {
			if (mine === asked) failure = describeFailure(error).message;
		} finally {
			if (mine === asked) checking = false;
		}
	}

	function commitDate() {
		if (!form) return;
		const typed = form.lock_date.trim();
		const date = typed ? parseDateInput(typed, check?.lock_date ?? today()) : '';
		dateProblem = date === null ? i18n.error('date.invalid') : '';
		if (date !== null) form.lock_date = date;
	}

	async function lookAgain(event: SubmitEvent) {
		event.preventDefault();
		if (!form || !check || checking || importing) return;
		commitDate();
		if (dateProblem) {
			await tick();
			return void document.getElementById('sie-lock-date')?.focus();
		}
		await look(choicesOf(form, check, chosen));
	}

	/* --- Importing it ---------------------------------------------------- */

	let confirmOpen = $state(false);
	let importing = $state(false);
	/** The imports that were just made: one, or one for each file. */
	let made = $state.raw<SieImport[]>([]);
	const done = $derived(nextOf(queue) || check ? undefined : made.at(-1));
	const sum = (of: (one: SieImport) => number) => made.reduce((all, one) => all + of(one), 0);

	function ask() {
		if (!check || importing) return;
		if (check.to_confirm && !confirmed) {
			confirmMissing = true;
			return void document.getElementById('sie-confirmed')?.focus();
		}
		if (check.kind === 'books') confirmOpen = true;
		else void bringIn();
	}

	async function bringIn() {
		confirmOpen = false;
		if (!check || !file || importing) return;
		importing = true;
		failure = '';
		const id = params.company;
		try {
			const brought = await importSie(id, file, chosen, {
				name,
				etag: check.etag,
				confirmed,
				key
			});
			if (id !== params.company) return;
			// The day to lock through and the account for a difference are
			// about this file only.
			const { encoding, kind, series } = chosen;
			forget();
			made = [...made, brought];
			const current = queue.find((one) => one.state === 'current');
			if (current) settle(current.key, { state: 'done', number: brought.number });
			// The books are another now: the rest of the client is told.
			await Promise.all([company.open(id), loadImports(id)]);
			if (id !== params.company) return;
			const next = nextOf(queue);
			if (next) {
				toast.success(s.queue.next(next.name));
				importing = false;
				return await takeNext({ encoding, kind, series });
			}
			await tick();
			document.getElementById('sie-done')?.focus();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				toast.error(s.planChanged);
				await look(chosen);
			} else
				failure = error instanceof ApiError && error.status === 0 ? s.noAnswer : problem.message;
		} finally {
			importing = false;
		}
	}

	/* --- What the company here lacks and the file has --------------------- */

	const offered = $derived(
		company.info && !company.info.organisation_number && company.can('company.write')
			? (check?.organisation_number ?? '')
			: ''
	);
	let savingNumber = $state(false);

	async function useNumber() {
		const info = company.info;
		if (!info || !offered || savingNumber) return;
		savingNumber = true;
		failure = '';
		try {
			await unwrap(
				api.PATCH('/companies/{company}', {
					params: { path: { company: info.id }, header: { 'If-Match': `"${info.etag}"` } },
					body: { organisation_number: offered }
				})
			);
			toast.success(s.numberSet);
			await company.open(info.id);
			await look(chosen);
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			savingNumber = false;
		}
	}

	/* --- What was found, to take along ------------------------------------ */

	function getFindings(from: SieCheck) {
		const effects = new Map(from.finding_counts.map((one) => [one.code, one.effect]));
		const textOf = (code: string) =>
			code in s.findings ? s.findings[code as keyof typeof s.findings] : s.unknownFinding;
		const table = findingsTable(
			s.findingsHead,
			from.findings.map((one) => [
				s.weights[one.weight],
				s.effects[effects.get(one.code) ?? 'none'],
				textOf(one.code),
				detailOf(one, i18n.language),
				one.line,
				one.code
			])
		);
		const address = URL.createObjectURL(new Blob([table], { type: 'text/csv;charset=utf-8' }));
		const anchor = document.createElement('a');
		anchor.href = address;
		anchor.download = `${name.replace(/\.[^.]*$/, '')} ${s.findingsFile}.csv`;
		anchor.click();
		// The browser has it by then.
		setTimeout(() => URL.revokeObjectURL(address), 60_000);
	}

	const link = 'text-primary underline underline-offset-4';

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['sie'],
		() => loadImports(params.company)
	);
</script>

<svelte:window
	onbeforeunload={(event: BeforeUnloadEvent) => {
		if (importing) event.preventDefault();
	}}
/>
<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-6">
	<div class="flex flex-col gap-2">
		<h1 class="text-xl font-semibold">{s.title}</h1>
		{#if mayImport}<p class="text-sm text-muted-foreground">{s.intro}</p>{/if}
	</div>

	{#if done}
		<Alert.Root id="sie-done" role="status" tabindex={-1} class="outline-none">
			<Alert.Title>
				{made.length > 1 ? s.queue.allDone(made.length) : s.done(done.number)}
			</Alert.Title>
			<Alert.Description class="flex flex-col gap-2">
				<p>
					{done.kind === 'books'
						? s.doneBooks(
								sum((one) => one.vouchers + one.balance_vouchers),
								sum((one) => one.accounts)
							)
						: s.doneVouchers(sum((one) => one.vouchers))}
				</p>
				<ul class="flex list-outside list-disc flex-col gap-1 pl-5">
					<li>
						<a class={link} href={resolve('/c/[company]/vouchers', to)}>{s.next.vouchers}</a>
					</li>
					{#if done.kind === 'books'}
						<li>
							<a class={link} href={resolve('/c/[company]/reports/trial-balance', to)}>
								{s.next.trialBalance}
							</a>
						</li>
						<li>
							<a class={link} href={resolve('/c/[company]/history', to)}>{s.next.check}</a>
						</li>
						{#if company.can('accounts.write')}
							<li>
								<a class={link} href={resolve('/c/[company]/accounts/vat-boxes', to)}>
									{s.next.vatBoxes}
								</a>
							</li>
						{/if}
						<li>{s.next.nextYear}</li>
					{/if}
				</ul>
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if mayImport}
		<SieChooser onfiles={take} again={check !== null} disabled={importing} />
	{/if}
	{#if queue.length > 0}<SieQueue entries={queue} />{/if}

	<p class={checking ? 'text-sm text-muted-foreground' : 'sr-only'} role="status">
		{checking ? s.checking : ''}
	</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if check && form}
		<section class="flex flex-col gap-5" aria-labelledby="sie-review">
			<h2 id="sie-review" tabindex="-1" class="text-base font-semibold break-words outline-none">
				{s.reviewTitle(name)}
			</h2>
			{#if company.info}
				<p class="-mt-3 text-sm">{s.into(company.info.name, check.has_vouchers)}</p>
			{/if}

			{#if check.stopped}
				<Alert.Root variant="destructive" role="note">
					<Alert.Title>{s.stopsTitle}</Alert.Title>
					<Alert.Description>
						<SieFindings {check} weight="stops" unfold={20} />
					</Alert.Description>
				</Alert.Root>
			{/if}
			{#if check.reconciliation.closing !== 'not-checked'}
				<SieVerdict found={check.reconciliation} />
			{/if}
			{#if offered}
				<div class="flex flex-col items-start gap-2 text-sm">
					<p>{s.numberMissing}</p>
					<Button
						type="button"
						variant="outline"
						disabled={savingNumber || checking || importing}
						onclick={useNumber}
					>
						{s.useNumber(offered)}
					</Button>
				</div>
			{/if}

			{#if check.program || check.company || check.accounts > 0 || check.vouchers > 0}
				<SieLeft {check} />
				<div class="grid gap-5 sm:grid-cols-2">
					{@render theFile(check)}
					{@render thePlan(check)}
				</div>
				{@render theChoices(check, form)}
			{/if}

			{#if check.to_confirm}
				<section
					class="flex flex-col gap-3 rounded-lg border border-warning p-4"
					aria-labelledby="sie-to-confirm"
				>
					<h3 id="sie-to-confirm" class="text-sm font-semibold">{s.confirmTitle}</h3>
					<SieFindings {check} weight="confirm" unfold={20} />
					{#if !check.stopped}
						<label class="flex items-start gap-2 text-sm font-medium">
							<input
								id="sie-confirmed"
								type="checkbox"
								class="mt-0.5 size-4 shrink-0"
								aria-invalid={confirmMissing ? 'true' : undefined}
								aria-describedby={confirmMissing ? 'sie-confirm-missing' : undefined}
								bind:checked={confirmed}
								onchange={() => (confirmMissing = false)}
							/>
							{s.confirm}
						</label>
						{#if confirmMissing}
							<p id="sie-confirm-missing" class="text-sm text-destructive" role="alert">
								{s.confirmFirst}
							</p>
						{/if}
					{/if}
				</section>
			{/if}

			{#if groupsOf(check, 'remark').length > 0}
				<section class="flex flex-col gap-2" aria-labelledby="sie-remarks">
					<h3 id="sie-remarks" class="text-sm font-semibold">{s.remarksTitle}</h3>
					<SieFindings {check} weight="remark" />
				</section>
			{/if}
			{#if check.findings.length > 0}
				<div>
					<Button type="button" variant="outline" size="sm" onclick={() => getFindings(check!)}>
						{s.getFindings}
					</Button>
				</div>
			{/if}

			{#if importing}
				<div class="flex flex-col gap-2" role="status">
					<label class="text-sm font-medium" for="sie-progress">{s.importing}</label>
					<progress id="sie-progress" class="w-full max-w-sm accent-primary"></progress>
					<p class="text-sm text-muted-foreground">{s.importingHelp}</p>
				</div>
			{:else if !check.stopped}
				{#if changed}
					<p class="text-sm text-muted-foreground">{s.changedFirst}</p>
				{:else}
					<div class="flex flex-wrap items-center gap-x-4 gap-y-2">
						<Button type="button" disabled={checking || savingNumber} onclick={ask}>
							{s.import}
						</Button>
						{#if check.kind === 'books'}
							<p class="min-w-48 flex-1 text-sm text-muted-foreground">
								{s.noUndo}
								{#if session.way === 'password'}{s.noUndoTry}{/if}
							</p>
						{/if}
					</div>
				{/if}
			{/if}
		</section>
	{/if}

	<section class="flex flex-col gap-2" aria-labelledby="sie-imports">
		<h2 id="sie-imports" class="text-base font-semibold">{s.importsTitle}</h2>
		{#if listFailure}
			<p class="text-sm text-destructive">{listFailure}</p>
		{:else if imports === null}
			<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
		{:else if imports.length === 0}
			<p class="text-sm text-muted-foreground">{s.noImports}</p>
		{:else}
			{@render theImports(imports)}
		{/if}
	</section>
</div>

{#snippet theFile(check: SieCheck)}
	<section class="flex min-w-0 flex-col gap-2" aria-labelledby="sie-file">
		<h3 id="sie-file" class="text-sm font-semibold">{s.file.title}</h3>
		<dl class="grid grid-cols-[auto_minmax(0,1fr)] gap-x-6 gap-y-1 text-sm break-words">
			{#each [[s.file.company, check.company], [s.file.organisationNumber, check.organisation_number], [s.file.program, [check.program, check.program_version]
						.filter(Boolean)
						.join(' ')], [s.file.written, check.written], [s.file.type, check.type]] as const as [label, value] (label)}
				{#if value}
					<dt class="text-muted-foreground">{label}</dt>
					<dd>{value}</dd>
				{/if}
			{/each}
		</dl>
	</section>
{/snippet}

{#snippet thePlan(check: SieCheck)}
	<section class="flex min-w-0 flex-col gap-2" aria-labelledby="sie-plan">
		<h3 id="sie-plan" class="text-sm font-semibold">{s.plan.title}</h3>
		<dl class="grid grid-cols-[auto_minmax(0,1fr)] gap-x-6 gap-y-1 text-sm">
			{#if check.years.length > 0}
				<dt class="text-muted-foreground">{s.plan.years}</dt>
				<dd class="font-mono">
					{#each check.years as year (year.start)}<div>{year.start} – {year.end}</div>{/each}
				</dd>
			{/if}
			<dt class="text-muted-foreground">{s.plan.vouchers}</dt>
			<dd data-testid="sie-vouchers">{check.vouchers}</dd>
			{#if check.balance_vouchers > 0}
				<dt class="text-muted-foreground">{s.plan.balanceEntries}</dt>
				<dd>{check.balance_vouchers}</dd>
			{/if}
			<dt class="text-muted-foreground">{s.plan.accounts}</dt>
			<dd>{check.accounts}</dd>
			<dt class="text-muted-foreground">{s.plan.newAccounts}</dt>
			<dd data-testid="sie-new-accounts">
				{check.new_accounts}{#if check.hidden_accounts > 0}, {s.plan.hiddenAccounts(
						check.hidden_accounts
					)}{/if}
			</dd>
		</dl>
		{#if check.kind === 'books' && check.years.length > 0 && queue.length === 0 && !check.stopped}
			{@const last = check.years.at(-1)!}
			<p class="text-xs text-muted-foreground">{s.moreYears(last.start, last.end)}</p>
		{/if}
		{#if check.shown_accounts > 0}
			<p class="text-sm">{s.plan.shownAccounts(check.shown_accounts)}</p>
		{/if}
		{#if check.hidden_accounts > 0}
			<p class="text-xs text-muted-foreground">{s.plan.hiddenHelp}</p>
		{/if}
		{#if check.balance_entries.length > 0}
			<details class="text-sm" open={check.balance_entries.length <= 3}>
				<summary class="cursor-pointer">{s.plan.balanceVouchers}</summary>
				<p class="mt-1 text-xs text-muted-foreground">{s.plan.balanceVouchersHelp}</p>
				<ul class="mt-2 flex max-h-64 flex-col gap-1.5 overflow-y-auto" data-testid="sie-balances">
					{#each check.balance_entries as one (one.series + one.number)}
						<li>
							<span class="font-medium">{one.series} {one.number}</span>
							<span class="font-mono">{one.date}</span>
							{s.plan.origins[one.origin]}
							<div class="text-muted-foreground">
								{s.plan.balanceEntry(one.rows, show(one.debit))}
							</div>
						</li>
					{/each}
				</ul>
			</details>
		{/if}
		{#if check.other_names.length > 0}
			<details class="text-sm">
				<summary class="cursor-pointer">{s.plan.otherNames(check.other_names.length)}</summary>
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="mt-2 max-h-64 overflow-auto rounded-lg border"
					role="region"
					aria-label={s.plan.otherNamesCaption}
					tabindex="0"
				>
					<table class="w-full">
						<caption class="sr-only">{s.plan.otherNamesCaption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-1.5 font-medium">{t.common.account}</th>
								<th scope="col" class="px-3 py-1.5 font-medium">{s.plan.here}</th>
								<th scope="col" class="px-3 py-1.5 font-medium">{s.plan.inFile}</th>
							</tr>
						</thead>
						<tbody>
							{#each check.other_names as one (one.number)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-1 text-left font-mono font-normal">
										{one.number}
									</th>
									<td class="px-3 py-1">{one.here}</td>
									<td class="px-3 py-1">{one.in_file}</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
			</details>
		{/if}
	</section>
{/snippet}

{#snippet theChoices(check: SieCheck, form: Form)}
	<form
		class="flex flex-col gap-5 rounded-lg border p-4"
		aria-labelledby="sie-choices"
		novalidate
		onsubmit={lookAgain}
	>
		<h3 id="sie-choices" class="text-sm font-semibold">{s.choices.title}</h3>
		<fieldset class="flex flex-col gap-2" disabled={importing}>
			<legend class="mb-2 text-sm font-medium">{s.choices.kind}</legend>
			{#each [['books', s.choices.books, s.choices.booksHelp], ['vouchers', s.choices.vouchers, s.choices.vouchersHelp]] as const as [kind, label, help] (kind)}
				<div class="flex items-start gap-2 text-sm">
					<input
						id="sie-kind-{kind}"
						type="radio"
						name="kind"
						value={kind}
						class="mt-0.5 size-4 shrink-0"
						aria-describedby="sie-kind-{kind}-help"
						checked={form.kind === kind}
						onchange={() => (form.kind = kind)}
					/>
					<div>
						<label for="sie-kind-{kind}">{label}</label>
						<p id="sie-kind-{kind}-help" class="text-xs text-muted-foreground">{help}</p>
					</div>
				</div>
			{/each}
			{#if check.kind_reason !== 'chosen' && form.kind === check.kind}
				<p class="text-xs text-muted-foreground">{s.choices.reasons[check.kind_reason]}</p>
			{/if}
		</fieldset>

		{#if check.encoding_certain && !chosen.encoding}
			<details class="text-sm">
				<summary class="cursor-pointer">
					{s.choices.encodingKnown(s.choices.encodings[check.encoding])}
				</summary>
				<div class="mt-3">{@render theEncoding(check, form)}</div>
			</details>
		{:else}
			{@render theEncoding(check, form)}
		{/if}

		<!-- What follows is about what the file was taken for when it was checked. -->
		{#if form.kind === check.kind && form.encoding === check.encoding}
			{#if check.series.length > 0}
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-label={s.choices.seriesCaption}
					tabindex="0"
				>
					<table class="w-full text-sm">
						<caption class="sr-only">{s.choices.seriesCaption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-2 font-medium">{s.choices.seriesInFile}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.choices.seriesHere}</th>
								<th scope="col" class="amount px-3 py-2 font-medium">{s.choices.count}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.choices.numbers}</th>
							</tr>
						</thead>
						<tbody>
							{#each check.series as one, at (one.in_file)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-1.5 text-left font-normal">
										{one.in_file || s.choices.noSeries}
									</th>
									<td class="px-3 py-1.5">
										<div class="flex items-center gap-2">
											{#if check.kind === 'vouchers' && series.some((here) => here.code === one.code)}
												<NativeSelect
													class="w-28"
													disabled={importing}
													aria-label={s.choices.seriesHereFor(one.in_file || s.choices.noSeries)}
													bind:value={form.series[at]}
												>
													{#each series as here (here.code)}
														<option value={here.code}>{here.code}</option>
													{/each}
												</NativeSelect>
											{:else}
												<Input
													class="w-28"
													maxlength={8}
													autocomplete="off"
													autocapitalize="none"
													spellcheck="false"
													disabled={importing}
													aria-label={s.choices.seriesHereFor(one.in_file || s.choices.noSeries)}
													bind:value={form.series[at]}
												/>
											{/if}
											{#if one.is_new}<Badge variant="outline">{s.choices.newSeries}</Badge>{/if}
										</div>
									</td>
									<td class="amount px-3 py-1.5">{one.vouchers}</td>
									<td class="px-3 py-1.5">
										{#if one.first}
											<span class="font-mono">{one.first}–{one.last}</span>
										{:else}
											{s.choices.numberedLater}
										{/if}
										{#if one.renumbered}
											<div class="text-xs text-muted-foreground">{s.choices.renumbered}</div>
										{/if}
										{#if one.gaps}
											<div class="text-xs text-muted-foreground">{s.choices.gaps(one.gaps)}</div>
										{/if}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
			{/if}

			{#if check.difference}
				<div class="flex flex-col gap-1.5">
					<Label for="sie-difference">{s.choices.differenceAccount(show(check.difference))}</Label>
					<Input
						id="sie-difference"
						name="difference_account"
						class="w-32 font-mono"
						inputmode="numeric"
						autocomplete="off"
						spellcheck="false"
						maxlength={64}
						disabled={importing}
						aria-describedby="sie-difference-help"
						bind:value={form.difference_account}
					/>
					<p id="sie-difference-help" class="text-xs text-muted-foreground">
						{s.choices.differenceHelp}
					</p>
				</div>
			{/if}

			{#if check.kind === 'books'}
				<div class="flex flex-col gap-1.5">
					<Label for="sie-lock-date">{s.choices.lockDate}</Label>
					<Input
						id="sie-lock-date"
						name="lock_date"
						class="w-40 font-mono"
						autocomplete="off"
						spellcheck="false"
						disabled={importing}
						aria-invalid={dateProblem ? 'true' : undefined}
						aria-describedby="sie-lock-date-help{dateProblem ? ' sie-lock-date-problem' : ''}"
						bind:value={form.lock_date}
						onblur={commitDate}
						oninput={() => (dateProblem = '')}
					/>
					{#if dateProblem}
						<p id="sie-lock-date-problem" class="text-sm text-destructive">{dateProblem}</p>
					{/if}
					<p id="sie-lock-date-help" class="text-xs text-muted-foreground">
						{s.choices.lockDateHelp}
					</p>
				</div>
			{:else if check.in_posted_period > 0 && check.open_day}
				<div class="flex items-start gap-2 text-sm">
					<input
						id="sie-redate"
						type="checkbox"
						name="redate"
						class="mt-0.5 size-4 shrink-0"
						disabled={importing}
						aria-describedby="sie-redate-help"
						bind:checked={form.redate}
					/>
					<div>
						<label for="sie-redate">
							{s.choices.redate(check.in_posted_period, check.open_day)}
						</label>
						<p id="sie-redate-help" class="text-xs text-muted-foreground">{s.choices.redateHelp}</p>
					</div>
				</div>
			{/if}
		{/if}

		<div>
			<Button
				type="submit"
				variant={changed ? 'default' : 'outline'}
				disabled={checking || importing}
			>
				{s.choices.checkAgain}
			</Button>
		</div>
	</form>
{/snippet}

{#snippet theEncoding(check: SieCheck, form: Form)}
	<div class="flex flex-col gap-1.5">
		<Label for="sie-encoding">{s.choices.encoding}</Label>
		<NativeSelect
			id="sie-encoding"
			name="encoding"
			class="max-w-64"
			disabled={importing}
			aria-describedby={check.samples.length > 0 ? 'sie-samples' : undefined}
			bind:value={() => form.encoding, (value) => (form.encoding = value)}
		>
			{#each encodings as one (one)}
				<option value={one}>{s.choices.encodings[one]}</option>
			{/each}
		</NativeSelect>
		{#if check.samples.length > 0}
			<p id="sie-samples" class="text-xs break-words text-muted-foreground">
				{s.choices.samples}
				<span class="text-foreground">{check.samples.slice(0, 5).join(' · ')}</span>
			</p>
		{/if}
	</div>
{/snippet}

{#snippet theImports(items: SieImport[])}
	<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
	<div
		class="overflow-x-auto rounded-lg border"
		role="region"
		aria-label={s.importsCaption}
		tabindex="0"
	>
		<table class="w-full text-sm">
			<caption class="sr-only">{s.importsCaption}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="px-3 py-2 font-medium">{s.number}</th>
					<th scope="col" class="px-3 py-2 font-medium">{s.time}</th>
					<th scope="col" class="min-w-44 px-3 py-2 font-medium">{s.file.title}</th>
					<th scope="col" class="px-3 py-2 font-medium">{s.kind}</th>
					<th scope="col" class="px-3 py-2 font-medium">{s.year}</th>
					<th scope="col" class="amount px-3 py-2 font-medium">{s.plan.vouchers}</th>
					<th scope="col" class="px-3 py-2 font-medium">{s.series}</th>
				</tr>
			</thead>
			<tbody>
				{#each items as one (one.number)}
					<tr class="border-b align-top last:border-b-0" id="import-{one.number}">
						<th scope="row" class="px-3 py-2 text-left font-medium">{one.number}</th>
						<td class="px-3 py-2 whitespace-nowrap">
							<span class="font-mono">{localMoment(one.imported_at)}</span>
							{#if one.imported_by}<div class="text-muted-foreground">{one.imported_by}</div>{/if}
						</td>
						<td class="px-3 py-2">
							{#if one.document}
								<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API -->
								<a
									class="{link} wrap-anywhere"
									href={contentAddress(params.company, one.document, true)}
									download
									data-sveltekit-reload
									title="SHA-256: {one.sha256}"
									aria-label={s.getFile(one.file_name)}
								>
									{one.file_name}
								</a>
								<!-- eslint-enable svelte/no-navigation-without-resolve -->
							{:else}
								{one.file_name}
							{/if}
							{#if one.program}<div class="text-muted-foreground">{one.program}</div>{/if}
						</td>
						<td class="px-3 py-2">{s.kinds[one.kind]}</td>
						<td class="px-3 py-2 font-mono whitespace-nowrap">
							{one.start && one.end ? `${one.start} – ${one.end}` : ''}
						</td>
						<td class="amount px-3 py-2">{one.vouchers + one.balance_vouchers}</td>
						<td class="px-3 py-2">{one.series ?? ''}</td>
					</tr>
				{/each}
			</tbody>
		</table>
	</div>
{/snippet}

<Dialog.Root bind:open={confirmOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{s.dialogTitle}</Dialog.Title>
			<Dialog.Description>
				{check ? s.dialogBody(check.vouchers + check.balance_vouchers, check.lock_date ?? '') : ''}
			</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (confirmOpen = false)}>
				{t.common.cancel}
			</Button>
			<!-- A second click while the dialog goes away is not a yes to the next file. -->
			<Button type="button" onclick={() => confirmOpen && void bringIn()}>{s.import}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
