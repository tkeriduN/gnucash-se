<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A statement from the bank is read in: a file is chosen or dropped, or rows
are pasted. What would be read in is shown first, with what is wrong and
what has to be confirmed; the columns of a table that is not known are
pointed out here. What is read in is what was shown, and nothing is entered
in the books by it (docs/design/17-bank-import.md, sections 3, 4 and 6).
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { ApiError, idempotencyKey } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import {
		checkStatement,
		chosenAccount,
		columnRoles,
		importStatement,
		layoutOf,
		loadBankAccounts,
		loadStatements,
		missingRoles,
		pastedFile,
		rolesOf,
		voucherText,
		type BankAccount,
		type BankCheck,
		type BankFinding,
		type BankLayout,
		type BankStatement,
		type ColumnRole
	} from '#lib/bank/bank.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import FileChooser from '#lib/components/app/sie-chooser.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const b = $derived(t.bank);
	const m = $derived(b.import);
	const mayWrite = $derived(company.can('bank.write'));
	const showApi = (amount: string) => formatApi(amount, { language: i18n.language });

	/* --- The bank account --------------------------------------------------- */

	let accounts = $state<BankAccount[]>([]);
	let wanted = $state<string | null>(untrack(() => page.url.searchParams.get('account')));
	let ready = $state(false);
	let failure = $state('');
	const account = $derived(chosenAccount(accounts, wanted));
	const offered = $derived(accounts.filter((one) => !one.hidden || one.id === account?.id));
	/* What the effects go by: the account is another object every time the
	 * accounts are read, and the same one all the same. */
	const accountId = $derived(account?.id ?? '');
	let statements = $state<BankStatement[]>([]);

	async function readAccounts() {
		try {
			accounts = await loadBankAccounts(params.company);
		} catch (error) {
			failure = describeFailure(error).message;
		}
		ready = true;
	}

	async function readStatements() {
		const id = accountId;
		if (!id) return void (statements = []);
		try {
			const read = await loadStatements(params.company, id);
			if (id === accountId) statements = read;
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void params.company;
		untrack(() => void readAccounts());
	});
	$effect(() => {
		void accountId;
		untrack(() => {
			forget();
			void readStatements();
		});
	});

	const linesHref = $derived(
		`${resolve('/c/[company]/bank', { company: params.company })}${accountId ? `?account=${accountId}` : ''}`
	);

	/* --- The file and what reading it in would do ---------------------------- */

	let chosen = $state<File | null>(null);
	let check = $state<BankCheck | null>(null);
	/** The columns that the file was last looked at with, if somebody
	 *  pointed them out: it is read in with the same. */
	let pointed = $state<BankLayout | undefined>();
	let roles = $state<ColumnRole[]>([]);
	let confirmed = $state(false);
	let checking = $state(false);
	let reading = $state(false);
	let done = $state<BankStatement | null>(null);
	let pasted = $state('');
	/* The same key when the reading in is asked for again after no answer. */
	let key = '';

	function forget() {
		chosen = null;
		check = null;
		pointed = undefined;
		roles = [];
		confirmed = false;
		done = null;
		failure = '';
	}

	const isTable = $derived((check?.preview.length ?? 0) > 0);
	const has = (code: string) => check?.findings.some((one) => one.code === code) ?? false;
	const columnsOpen = $derived(
		pointed !== undefined || has('bank.layout-unknown') || has('bank.layout-guessed')
	);
	const missing = $derived(missingRoles(roles));
	const of = (weight: BankFinding['weight']) =>
		(check?.findings ?? []).filter((one) => one.weight === weight);

	function findingText(finding: BankFinding): string {
		const text = (m.findings as Record<string, string | ((detail: string) => string)>)[
			finding.code
		];
		const said =
			text === undefined
				? `${finding.code}${finding.detail ? `: ${finding.detail}` : ''}`
				: typeof text === 'string'
					? text
					: text(finding.detail ?? '');
		return finding.row > 0 ? `${said} (${m.row(finding.row)})` : said;
	}

	let asked = 0;
	async function look(file: File, layout?: BankLayout) {
		const id = accountId;
		if (!id || checking || reading) return;
		const mine = ++asked;
		checking = true;
		failure = '';
		done = null;
		try {
			const answer = await checkStatement(params.company, id, file, layout);
			if (mine !== asked) return;
			chosen = file;
			check = answer;
			pointed = layout;
			roles = rolesOf(answer.layout, Math.max(0, ...answer.preview.map((row) => row.length)));
			confirmed = false;
			key = idempotencyKey();
			await tick();
			document.getElementById('bank-check-heading')?.focus();
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		} finally {
			if (mine === asked) checking = false;
		}
	}

	async function readIn() {
		const id = accountId;
		if (!id || !chosen || !check || reading) return;
		reading = true;
		failure = '';
		try {
			const statement = await importStatement(params.company, id, chosen, {
				name: chosen.name,
				etag: check.etag,
				confirmed,
				key,
				layout: pointed
			});
			forget();
			done = statement;
			await Promise.all([readAccounts(), readStatements()]);
			await tick();
			document.getElementById('bank-done')?.focus();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				reading = false;
				await look(chosen, pointed);
				failure = m.changed;
			} else
				failure = error instanceof ApiError && error.status === 0 ? m.noAnswer : problem.message;
		} finally {
			reading = false;
		}
	}
</script>

<svelte:head><title>{m.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-4">
	<p class="text-sm">
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in linesHref -->
		<a class="text-primary underline underline-offset-4" href={linesHref}>← {b.title}</a>
	</p>
	<h1 class="text-xl font-semibold">{m.title}</h1>
	{#if mayWrite}<p class="max-w-prose text-sm text-muted-foreground">{m.intro}</p>{/if}

	{#if !ready}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if !account}
		<p class="text-sm">
			{b.noAccounts}
			{b.noAccountsHelp}
		</p>
	{:else}
		<div class="flex flex-col gap-1.5">
			<Label for="bank-account">{b.account}</Label>
			<NativeSelect
				id="bank-account"
				class="w-64 max-w-full"
				value={account.id}
				disabled={checking || reading}
				onchange={(event: Event) => (wanted = (event.currentTarget as HTMLSelectElement).value)}
			>
				{#each offered as one (one.id)}
					<option value={one.id}>{one.name}</option>
				{/each}
			</NativeSelect>
		</div>

		{#if done}
			<Alert.Root id="bank-done" tabindex={-1} class="outline-none">
				<Alert.Title>{m.done(done.lines, done.number)}</Alert.Title>
				<Alert.Description>
					<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in linesHref -->
					<a class="font-medium text-primary underline underline-offset-4" href={linesHref}>
						{m.toLines}
					</a>
				</Alert.Description>
			</Alert.Root>
		{/if}

		{#if mayWrite}
			<FileChooser
				accept=".csv,.txt,.tsv,.xlsx,.xml"
				multiple={false}
				again={check !== null}
				disabled={checking || reading}
				texts={m}
				onfiles={(files: File[]) => look(files[0])}
			/>
			{#if !check}
				<form
					class="flex flex-col gap-2"
					onsubmit={(event) => {
						event.preventDefault();
						if (pasted.trim()) void look(pastedFile(pasted, m.pastedName));
					}}
				>
					<div class="flex flex-col gap-1.5">
						<Label for="bank-pasted">{m.paste}</Label>
						<Textarea
							id="bank-pasted"
							rows={4}
							class="font-mono text-xs"
							spellcheck="false"
							aria-describedby="bank-pasted-help"
							bind:value={pasted}
						/>
						<p id="bank-pasted-help" class="text-xs text-muted-foreground">{m.pasteHelp}</p>
					</div>
					<div>
						<Button type="submit" variant="outline" disabled={checking || !pasted.trim()}>
							{m.pasteLook}
						</Button>
					</div>
				</form>
			{/if}
		{/if}

		{#if checking}
			<p class="text-sm text-muted-foreground" role="status">{m.checking}</p>
		{/if}
		{#if failure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}

		{#if check && chosen}
			<section class="flex flex-col gap-4" aria-labelledby="bank-check-heading">
				<h2
					id="bank-check-heading"
					class="text-base font-semibold break-all outline-none"
					tabindex="-1"
				>
					{chosen.name}
				</h2>
				<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm" data-testid="bank-check">
					<dt class="text-muted-foreground">{m.kind}</dt>
					<dd>{m.kinds[check.kind]}</dd>
					{#if check.bank}
						<dt class="text-muted-foreground">{m.bank}</dt>
						<dd>{check.bank}</dd>
					{/if}
					{#if check.account}
						<dt class="text-muted-foreground">{m.accountInFile}</dt>
						<dd class="font-mono break-all">{check.account}</dd>
					{/if}
					{#if check.from && check.to}
						<dt class="text-muted-foreground">{m.period}</dt>
						<dd>{m.periodValue(check.from, check.to)}</dd>
					{/if}
					{#if check.opening}
						<dt class="text-muted-foreground">{m.opening}</dt>
						<dd class="amount justify-self-start">{showApi(check.opening)}</dd>
					{/if}
					{#if check.closing}
						<dt class="text-muted-foreground">{m.closing}</dt>
						<dd class="amount justify-self-start">{showApi(check.closing)}</dd>
					{/if}
					<dt class="text-muted-foreground">{m.linesLabel}</dt>
					<dd>{m.linesValue(check.lines, check.new_lines, check.known_lines)}</dd>
					{#if check.new_lines > 0}
						<dt class="text-muted-foreground">{m.moneyIn}</dt>
						<dd class="amount justify-self-start">{showApi(check.money_in)}</dd>
						<dt class="text-muted-foreground">{m.moneyOut}</dt>
						<dd class="amount justify-self-start">{showApi(check.money_out)}</dd>
					{/if}
				</dl>

				{#each [{ weight: 'stops', title: m.stops }, { weight: 'confirm', title: m.confirm }, { weight: 'remark', title: m.remarks }] as const as group (group.weight)}
					{@const found = of(group.weight)}
					{#if found.length > 0}
						<Alert.Root
							variant={group.weight === 'stops' ? 'destructive' : 'default'}
							data-findings={group.weight}
						>
							<Alert.Title>{group.title}</Alert.Title>
							<Alert.Description>
								<ul class="list-disc pl-5">
									{#each found as finding, at (at)}
										<li data-finding={finding.code}>{findingText(finding)}</li>
									{/each}
								</ul>
							</Alert.Description>
						</Alert.Root>
					{/if}
				{/each}
				{#if check.more_findings > 0}
					<p class="text-sm text-muted-foreground">{m.moreFindings(check.more_findings)}</p>
				{/if}

				{#if isTable}
					<details open={columnsOpen} class="rounded-lg border px-3 py-2">
						<summary class="cursor-pointer text-sm font-medium">{m.columns}</summary>
						<div class="mt-2 flex flex-col gap-3">
							<p class="max-w-prose text-sm text-muted-foreground">{m.columnsHelp}</p>
							<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
							<div
								class="overflow-x-auto rounded-lg border"
								role="region"
								aria-label={m.columns}
								tabindex="0"
							>
								<table class="w-full text-xs">
									<thead class="bg-muted/50 text-left">
										<tr class="border-b">
											<th scope="col" class="px-2 py-1 font-medium">
												<span class="sr-only">{m.rowHeading}</span>
											</th>
											{#each roles.keys() as at (at)}
												<th scope="col" class="min-w-28 px-1 py-1 font-medium">
													<NativeSelect
														class="h-7 text-xs"
														aria-label={m.column(at + 1)}
														bind:value={roles[at]}
													>
														<option value="">{m.roles['']}</option>
														{#each columnRoles as role (role)}
															<option value={role}>{m.roles[role]}</option>
														{/each}
													</NativeSelect>
												</th>
											{/each}
										</tr>
									</thead>
									<tbody>
										{#each check.preview.slice(0, 12) as row, at (at)}
											<tr class="border-b last:border-b-0">
												<th
													scope="row"
													class="px-2 py-1 text-right font-normal text-muted-foreground"
												>
													{check.preview_rows[at] ?? at + 1}
												</th>
												{#each roles.keys() as column (column)}
													{@const cell = row[column] ?? ''}
													<td class="max-w-64 truncate px-2 py-1" title={cell}>{cell}</td>
												{/each}
											</tr>
										{/each}
									</tbody>
								</table>
							</div>
							{#if missing.length > 0}
								<ul id="bank-columns-missing" class="text-sm text-destructive">
									{#each missing as one (one)}<li>{m.missing[one]}</li>{/each}
								</ul>
							{/if}
							<div>
								<Button
									type="button"
									variant="outline"
									disabled={checking || reading || missing.length > 0}
									aria-describedby={missing.length > 0 ? 'bank-columns-missing' : undefined}
									onclick={() => chosen && look(chosen, layoutOf(roles, check?.layout))}
								>
									{m.lookAgain}
								</Button>
							</div>
						</div>
					</details>
				{/if}

				{#if check.first_lines.length > 0}
					<div class="flex flex-col gap-2">
						<h3 id="bank-first-lines" class="text-sm font-semibold">{m.firstLines}</h3>
						<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
						<div
							class="max-h-96 overflow-auto rounded-lg border"
							role="region"
							aria-labelledby="bank-first-lines"
							tabindex="0"
						>
							<table class="w-full min-w-[32rem] text-sm">
								<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
									<tr class="border-b">
										<th scope="col" class="w-28 px-2 py-2 font-medium">{b.day}</th>
										<th scope="col" class="px-2 py-2 font-medium">{b.text}</th>
										<th scope="col" class="amount w-32 px-2 py-2 font-medium">{b.amount}</th>
										<th scope="col" class="amount w-32 px-2 py-2 font-medium">{b.balance}</th>
									</tr>
								</thead>
								<tbody>
									{#each check.first_lines as line (line.number)}
										<tr class="border-b last:border-b-0">
											<td class="px-2 py-1 font-mono">{line.date}</td>
											<td class="px-2 py-1 break-words">
												{voucherText(line)}
												{#if line.reference}
													<span class="font-mono text-muted-foreground">{line.reference}</span>
												{/if}
											</td>
											<td class="amount px-2 py-1">{showApi(line.amount)}</td>
											<td class="amount px-2 py-1">{line.balance ? showApi(line.balance) : ''}</td>
										</tr>
									{/each}
								</tbody>
							</table>
						</div>
						{#if check.new_lines > check.first_lines.length}
							<p class="text-xs text-muted-foreground">
								{m.firstLinesMore(check.first_lines.length, check.new_lines)}
							</p>
						{/if}
					</div>
				{/if}

				{#if mayWrite && !check.stopped && check.new_lines > 0}
					{#if check.to_confirm}
						<label class="flex items-center gap-2 text-sm">
							<Checkbox bind:checked={confirmed} />
							{m.confirmBox}
						</label>
					{/if}
					<div>
						<Button
							type="button"
							disabled={reading || checking || (check.to_confirm && !confirmed)}
							onclick={readIn}
						>
							{reading ? m.reading : m.readIn(check.new_lines)}
						</Button>
					</div>
				{/if}
			</section>
		{/if}

		<section class="flex flex-col gap-2" aria-labelledby="bank-statements-heading">
			<h2 id="bank-statements-heading" class="text-base font-semibold">{m.statements}</h2>
			{#if statements.length === 0}
				<p class="text-sm text-muted-foreground">{m.noStatements}</p>
			{:else}
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="bank-statements-heading"
					tabindex="0"
				>
					<table class="w-full min-w-[40rem] text-sm" data-testid="bank-statements">
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="w-12 px-2 py-2 font-medium">{m.number}</th>
								<th scope="col" class="px-2 py-2 font-medium">{m.file}</th>
								<th scope="col" class="px-2 py-2 font-medium">{m.period}</th>
								<th scope="col" class="amount w-20 px-2 py-2 font-medium">{m.linesLabel}</th>
								<th scope="col" class="amount w-24 px-2 py-2 font-medium">{m.known}</th>
								<th scope="col" class="px-2 py-2 font-medium">{m.readAt}</th>
							</tr>
						</thead>
						<tbody>
							{#each statements as statement (statement.id)}
								<tr class="border-b last:border-b-0">
									<td class="px-2 py-1">{statement.number}</td>
									<td class="px-2 py-1 break-all">{statement.file_name}</td>
									<td class="px-2 py-1 whitespace-nowrap">
										{statement.from && statement.to
											? m.periodValue(statement.from, statement.to)
											: ''}
									</td>
									<td class="amount px-2 py-1">{statement.lines}</td>
									<td class="amount px-2 py-1">{statement.known_lines}</td>
									<td class="px-2 py-1">
										{localMoment(statement.made_at)}
										{statement.made_by ?? ''}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
			{/if}
		</section>
	{/if}
</div>
