<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The lines of the bank's statements, and what they are in the books
(docs/design/17-bank-import.md, section 6). The lines that something is
left to do with are taken from the top, with the line on one side and what
it could be on the other: a suggestion is accepted, or the line is entered
as a voucher, held against one that is there, entered as the payment of
invoices, or struck out. Nothing is entered until somebody says so.
-->
<script lang="ts">
	import PencilIcon from '@lucide/svelte/icons/pencil';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import {
		certainMatches,
		chosenAccount,
		createMatch,
		deleteMatch,
		draftOfEntry,
		draftOfLine,
		enteredMatch,
		leftOf,
		listLines,
		loadBankAccounts,
		voucherText,
		type BankAccount,
		type BankLine,
		type BankSuggestion,
		type NewBankMatch
	} from '#lib/bank/bank.js';
	import BankAccountDialog from '#lib/components/app/bank-account-dialog.svelte';
	import BankInvoicePicker from '#lib/components/app/bank-invoice-picker.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import VoucherFinder from '#lib/components/app/voucher-finder.svelte';
	import VoucherWriter from '#lib/components/app/voucher-writer.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Tabs from '#lib/components/ui/tabs/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount, formatApi, fromApi, toApi, zero } from '#lib/money.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import type { Draft } from '#lib/vouchers/draft.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const b = $derived(t.bank);
	const mayWrite = $derived(company.can('bank.write'));
	const mayPay = $derived(company.can('invoices.issue'));
	const pageSize = 25;
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const showApi = (amount: string) => formatApi(amount, { language: i18n.language });

	/* --- The bank accounts ------------------------------------------------ */

	let accounts = $state<BankAccount[]>([]);
	let wanted = $state<string | null>(untrack(() => page.url.searchParams.get('account')));
	let ready = $state(false);
	let failure = $state('');
	const account = $derived(chosenAccount(accounts, wanted));
	const offered = $derived(accounts.filter((one) => !one.hidden || one.id === account?.id));
	/* What the effects go by: the account is another object every time the
	 * accounts are read, and the same one all the same. */
	const accountId = $derived(account?.id ?? '');

	async function readAccounts() {
		try {
			accounts = await loadBankAccounts(params.company);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		ready = true;
	}

	$effect(() => {
		void params.company;
		untrack(() => void readAccounts());
	});

	let books = $state<Books | null>(null);
	$effect(() => {
		if (company.info && !books)
			void loadBooks(company.info).then(
				(read) => (books = read),
				(error) => (failure = describeFailure(error).message)
			);
	});
	const numberOf = (id: string) => books?.context.accounts.get(id)?.number ?? '';

	let accountDialog = $state<{ openWith: (account: BankAccount | null) => void }>();

	/* --- The lines -------------------------------------------------------- */

	type View = 'todo' | 'done' | 'struck' | 'all';
	let view = $state<View>('todo');
	let typing = $state('');
	let search = $state('');
	let lines = $state<BankLine[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let selected = $state('');
	const shown = $derived(lines.find((one) => one.id === selected));

	/* Only the answer to what was asked last is shown. */
	let asked = 0;

	/** Read the lines: the first page, the page after those that are there
	 *  (@a more), or as many as are there now (@a again). */
	async function load(how: 'first' | 'more' | 'again' = 'first') {
		const id = accountId;
		if (!id) {
			lines = [];
			next = '';
			loaded = ready;
			return;
		}
		const mine = ++asked;
		const more = how === 'more' && next !== '';
		try {
			const read = await listLines(params.company, {
				bank_account: id,
				...(view !== 'all' && { state: view }),
				text: search,
				limit: how === 'again' ? Math.min(Math.max(pageSize, lines.length), 200) : pageSize,
				suggestions: view === 'todo' || view === 'all',
				// A pile is taken from the top; what is looked up is most often late.
				newestFirst: view !== 'todo',
				...(more && { after: next })
			});
			if (mine !== asked) return;
			const there = new Set(more ? lines.map((one) => one.id) : []);
			lines = [...(more ? lines : []), ...read.items.filter((one) => !there.has(one.id))];
			next = read.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
			if (!more) lines = [];
		}
		loaded = true;
		if (!lines.some((one) => one.id === selected))
			selected = view === 'todo' ? (lines[0]?.id ?? '') : '';
	}

	$effect(() => {
		void [view, search, accountId, ready];
		untrack(() => void load());
	});

	/* --- Doing something with a line ---------------------------------------- */

	let busy = $state(false);
	let actionFailure = $state('');
	let way = $state('enter');
	let reason = $state('');
	let reasonProblem = $state('');
	/* The voucher that the form begins as: counts up when it is another one. */
	let draftVersion = $state(0);
	let suggested = $state<Draft | null>(null);

	$effect(() => {
		void selected;
		untrack(() => {
			actionFailure = '';
			reason = '';
			reasonProblem = '';
			suggested = null;
			way = 'enter';
		});
	});

	/** The lines are read again after something was done, and the one that
	 *  comes next is shown; the focus goes to its heading. */
	async function wentOn(said: string) {
		const was = selected;
		const at = lines.findIndex((one) => one.id === was);
		const after = lines.slice(at + 1).map((one) => one.id);
		await Promise.all([load('again'), readAccounts()]);
		if (view === 'todo') {
			const still = new Set(lines.map((one) => one.id));
			// The same line, if something is left of it; else the next one.
			selected = still.has(was) ? was : (after.find((id) => still.has(id)) ?? lines[0]?.id ?? '');
		}
		// A voucher that was just written says for itself that it is saved.
		if (said) toast.success(said);
		await tick();
		document.getElementById(selected ? 'bank-line-heading' : 'bank-lines-heading')?.focus();
	}

	async function send(match: NewBankMatch, said: string) {
		if (busy) return;
		busy = true;
		actionFailure = '';
		try {
			await createMatch(params.company, match, idempotencyKey());
			await wentOn(said);
		} catch (error) {
			actionFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	async function takeBack(id: string) {
		if (busy) return;
		busy = true;
		actionFailure = '';
		try {
			await deleteMatch(params.company, id);
			await wentOn(b.tookBack);
		} catch (error) {
			actionFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	/** The voucher that was written is entered and held against the line in
	 *  one step; the form gets the voucher as the server has it. */
	async function enter(line: BankLine, entry: Schemas['NewVoucher']): Promise<Schemas['Voucher']> {
		const match = await createMatch(params.company, enteredMatch(line, entry), idempotencyKey());
		return unwrap(
			api.GET('/companies/{company}/vouchers/{voucher}', {
				params: { path: { company: params.company, voucher: match.voucher ?? '' } }
			})
		);
	}

	const certain = $derived(mayWrite ? certainMatches(lines).filter(mayAccept) : []);
	let accepting = $state(false);

	function mayAccept(one: { match: NewBankMatch }) {
		return one.match.how !== 'payment' || mayPay;
	}

	async function acceptAll() {
		if (busy || accepting || certain.length === 0) return;
		accepting = true;
		actionFailure = '';
		let done = 0;
		let failed = 0;
		for (const one of certain)
			try {
				await createMatch(params.company, one.match, idempotencyKey());
				++done;
			} catch {
				// It stays where it is, to be looked at by itself.
				++failed;
			}
		accepting = false;
		await wentOn(failed === 0 ? b.acceptedAll(done) : b.acceptedSome(done, failed));
	}

	/* --- What a suggestion says --------------------------------------------- */

	const voucherOf = (one: {
		voucher_label?: string;
		voucher_date?: string;
		voucher_text?: string;
	}) =>
		[one.voucher_label ?? `(${b.unposted})`, one.voucher_date, one.voucher_text]
			.filter(Boolean)
			.join(' ');

	function about(suggestion: BankSuggestion): string {
		switch (suggestion.kind) {
			case 'voucher':
				return voucherOf(suggestion);
			case 'invoice':
			case 'supplier-invoice':
				return suggestion.invoices.map((one) => `${one.number} ${one.name}`.trim()).join(', ');
			case 'transfer':
				return b.transferWith(suggestion.other_bank_account ?? '');
			default:
				return b.history(suggestion.times, suggestion.of);
		}
	}

	function changeFirst(line: BankLine, suggestion: BankSuggestion) {
		if (!suggestion.match.entry || !books) return;
		suggested = draftOfEntry(suggestion.match.entry, line.date, books.defaultSeries);
		++draftVersion;
		way = 'enter';
		void tick().then(() => document.getElementById('quick-line')?.focus());
	}

	const stateBadge = (state: BankLine['state']) =>
		state === 'done' ? 'secondary' : state === 'struck' ? 'outline' : 'default';

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['bank-accounts', 'bank-lines', 'bank-matches', 'bank-statements'],
		() => Promise.all([load('again'), readAccounts()])
	);
</script>

<svelte:head><title>{b.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-[110rem] flex-col gap-4">
	<h1 class="text-xl font-semibold">{b.title}</h1>
	<p class="max-w-prose text-sm text-muted-foreground">{b.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !ready}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if !account}
		<div class="flex flex-col items-start gap-3">
			<p class="text-sm font-medium">{b.noAccounts}</p>
			<p class="max-w-prose text-sm text-muted-foreground">{b.noAccountsHelp}</p>
			{#if mayWrite && books}
				<Button type="button" onclick={() => accountDialog?.openWith(null)}>{b.addAccount}</Button>
			{/if}
		</div>
	{:else}
		<div class="flex flex-wrap items-end gap-x-4 gap-y-3">
			<div class="flex flex-col gap-1.5">
				<Label for="bank-account">{b.account}</Label>
				<NativeSelect
					id="bank-account"
					class="w-64 max-w-full"
					value={account.id}
					onchange={(event: Event) => (wanted = (event.currentTarget as HTMLSelectElement).value)}
				>
					{#each offered as one (one.id)}
						<option value={one.id}>
							{one.name}{one.hidden ? ` (${b.hiddenAccount})` : ''}
						</option>
					{/each}
				</NativeSelect>
			</div>
			<div class="flex flex-wrap items-center gap-2">
				{#if mayWrite}
					<Button
						variant="default"
						href="{resolve('/c/[company]/bank/import', {
							company: params.company
						})}?account={account.id}"
					>
						{b.readIn}
					</Button>
				{/if}
				<Button
					variant="outline"
					href="{resolve('/c/[company]/bank/reconciliation', {
						company: params.company
					})}?account={account.id}"
				>
					{b.reconcile}
				</Button>
				{#if mayWrite && books}
					<Button
						type="button"
						variant="ghost"
						size="icon"
						title={b.editAccount}
						aria-label={b.editAccount}
						onclick={() => accountDialog?.openWith(account)}
					>
						<PencilIcon aria-hidden="true" />
					</Button>
					<Button type="button" variant="ghost" onclick={() => accountDialog?.openWith(null)}>
						{b.addAccount}
					</Button>
				{/if}
			</div>
		</div>
		<p class="text-sm" data-testid="bank-summary">
			{b.accountOf(account.account_number, account.account_name ?? '')}.
			{#if account.last_date}
				<span class="font-medium">{b.toDo(account.todo)}</span>,
				{b.through(account.last_date, account.last_balance ? showApi(account.last_balance) : '')}.
			{:else}
				{b.nothingRead}
			{/if}
		</p>

		<div class="@container">
			<div class="grid gap-6 @min-[68rem]:grid-cols-[minmax(0,2fr)_minmax(0,3fr)]">
				<section class="flex min-w-0 flex-col gap-3" aria-labelledby="bank-lines-heading">
					<search class="flex flex-wrap items-end gap-3">
						<div class="flex flex-col gap-1.5">
							<Label for="bank-view">{b.show}</Label>
							<NativeSelect id="bank-view" class="w-36" bind:value={view}>
								<option value="todo">{b.states.todo}</option>
								<option value="done">{b.states.done}</option>
								<option value="struck">{b.states.struck}</option>
								<option value="all">{b.allStates}</option>
							</NativeSelect>
						</div>
						<form
							class="flex min-w-48 flex-1 flex-col gap-1.5"
							onsubmit={(event) => {
								event.preventDefault();
								search = typing.trim();
							}}
						>
							<Label for="bank-search">{b.search}</Label>
							<Input
								id="bank-search"
								type="search"
								autocomplete="off"
								bind:value={typing}
								onchange={() => (search = typing.trim())}
							/>
						</form>
					</search>
					{#if certain.length > 0}
						<div class="flex flex-col gap-1">
							<div>
								<Button
									type="button"
									variant="outline"
									disabled={busy || accepting}
									aria-describedby="bank-accept-all-help"
									onclick={acceptAll}
								>
									{accepting ? b.accepting : b.acceptAll(certain.length)}
								</Button>
							</div>
							<p id="bank-accept-all-help" class="max-w-prose text-xs text-muted-foreground">
								{b.acceptAllHelp}
							</p>
						</div>
					{/if}
					<h2 id="bank-lines-heading" class="text-base font-semibold" tabindex="-1">
						{b.lines(`${lines.length}${next ? '+' : ''}`)}
					</h2>
					{#if !loaded}
						<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
					{:else if lines.length === 0}
						<p class="text-sm text-muted-foreground" role="status">
							{search || view !== 'todo' ? b.noMatch : b.empty}
						</p>
					{:else}
						<ul class="flex flex-col divide-y rounded-lg border" data-testid="bank-lines">
							{#each lines as line (line.id)}
								{@const first = line.suggestions[0]}
								<li>
									<button
										type="button"
										class="flex w-full flex-wrap items-baseline gap-x-3 gap-y-1 px-3 py-2 text-left text-sm
											outline-none hover:bg-accent focus-visible:ring-3 focus-visible:ring-ring/50
											{line.id === selected ? 'bg-accent' : ''}"
										aria-current={line.id === selected ? 'true' : undefined}
										onclick={() => (selected = line.id)}
									>
										<span class="font-mono">{line.date}</span>
										<span class="min-w-32 flex-1 break-words">{voucherText(line) || '–'}</span>
										<span class="amount">{showApi(line.amount)}</span>
										<span class="flex w-full flex-wrap items-center gap-2">
											{#if view !== 'todo'}
												<Badge variant={stateBadge(line.state)}>{b.states[line.state]}</Badge>
											{/if}
											{#if first}
												<Badge variant={first.certain ? 'default' : 'outline'}>
													{b.kinds[first.kind]}
												</Badge>
												<span class="min-w-0 flex-1 truncate text-xs text-muted-foreground">
													{about(first)}
												</span>
											{/if}
										</span>
									</button>
								</li>
							{/each}
						</ul>
						{#if next}
							<div>
								<Button variant="outline" size="sm" onclick={() => load('more')}>{b.more}</Button>
							</div>
						{/if}
					{/if}
				</section>

				<div class="flex min-w-0 flex-col gap-4">
					{#if !shown}
						{#if lines.length > 0}
							<p class="text-sm text-muted-foreground">{b.choosePrompt}</p>
						{/if}
					{:else}
						{@const left = leftOf(shown)}
						<section class="flex flex-col gap-2" aria-labelledby="bank-line-heading">
							<div class="flex flex-wrap items-center gap-2">
								<h2
									id="bank-line-heading"
									class="text-base font-semibold break-words outline-none"
									tabindex="-1"
								>
									{voucherText(shown) || b.lineHeading}
								</h2>
								<Badge variant={stateBadge(shown.state)}>{b.states[shown.state]}</Badge>
							</div>
							<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
								<dt class="text-muted-foreground">{b.day}</dt>
								<dd class="font-mono">{shown.date}</dd>
								<dt class="text-muted-foreground">{b.amount}</dt>
								<dd class="amount justify-self-start">{showApi(shown.amount)}</dd>
								{#if shown.state === 'todo' && left !== fromApi(shown.amount)}
									<dt class="text-muted-foreground">{b.left}</dt>
									<dd class="amount justify-self-start">{show(left)}</dd>
								{/if}
								{#if shown.text}
									<dt class="text-muted-foreground">{b.text}</dt>
									<dd class="break-words">{shown.text}</dd>
								{/if}
								{#if shown.counterparty}
									<dt class="text-muted-foreground">{b.counterparty}</dt>
									<dd class="break-words">
										{shown.counterparty}
										{#if shown.counterparty_account}
											<span class="font-mono text-muted-foreground">
												{shown.counterparty_account}
											</span>
										{/if}
									</dd>
								{/if}
								{#if shown.reference}
									<dt class="text-muted-foreground">{b.reference}</dt>
									<dd class="font-mono break-all">{shown.reference}</dd>
								{/if}
								{#if shown.balance}
									<dt class="text-muted-foreground">{b.balance}</dt>
									<dd class="amount justify-self-start">{showApi(shown.balance)}</dd>
								{/if}
								{#if shown.parts.length > 0}
									<dt class="text-muted-foreground">{b.part}</dt>
									<dd>
										<ul>
											{#each shown.parts as part, at (at)}
												<li class="break-words">
													<span class="amount">{showApi(part.amount)}</span>
													{[part.counterparty, part.text, part.reference]
														.filter(Boolean)
														.join(', ')}
												</li>
											{/each}
										</ul>
									</dd>
								{/if}
							</dl>
							{#if shown.row > 0}
								<p class="text-xs text-muted-foreground">{b.ofStatement(shown.row)}</p>
							{/if}
						</section>

						{#if actionFailure}
							<Alert.Root variant="destructive" role="alert">
								<Alert.Description>{actionFailure}</Alert.Description>
							</Alert.Root>
						{/if}

						{#if shown.matches.length > 0}
							<section class="flex flex-col gap-2" aria-labelledby="bank-done-heading">
								<h3 id="bank-done-heading" class="text-sm font-semibold">{b.doneHeading}</h3>
								<ul class="flex flex-col divide-y rounded-lg border" data-testid="bank-matches">
									{#each shown.matches as match (match.id)}
										{@const what = [
											b.how[match.how],
											match.how === 'struck' ? (match.reason ?? '') : voucherOf(match)
										]
											.filter(Boolean)
											.join(': ')}
										<li class="flex flex-wrap items-center gap-x-3 gap-y-1 px-3 py-1.5 text-sm">
											<span class="min-w-32 flex-1 break-words">
												{b.how[match.how]}{#if match.how === 'struck'}{match.reason
														? `: ${match.reason}`
														: ''}{:else if match.voucher}:
													<a
														class="inline-flex min-h-6 items-center text-primary underline underline-offset-4"
														href={resolve('/c/[company]/vouchers/[voucher]', {
															company: params.company,
															voucher: match.voucher
														})}
													>
														{voucherOf(match)}
													</a>
												{/if}
											</span>
											<span class="amount">{showApi(match.amount)}</span>
											{#if mayWrite}
												<Button
													type="button"
													variant="outline"
													size="sm"
													disabled={busy}
													aria-label={b.takeBackOf(what)}
													onclick={() => takeBack(match.id)}
												>
													{b.takeBack}
												</Button>
											{/if}
										</li>
									{/each}
								</ul>
								{#if mayWrite}
									<p class="text-xs text-muted-foreground">{b.takeBackHelp}</p>
								{/if}
							</section>
						{/if}

						{#if shown.state === 'todo' && mayWrite}
							<section class="flex flex-col gap-2" aria-labelledby="bank-suggestions-heading">
								<h3 id="bank-suggestions-heading" class="text-sm font-semibold">{b.suggestions}</h3>
								{#if shown.suggestions.length === 0}
									<p class="text-sm text-muted-foreground">{b.noSuggestions}</p>
								{:else}
									<ul class="flex flex-col gap-2" data-testid="bank-suggestions">
										{#each shown.suggestions as suggestion, at (at)}
											{@const payment = suggestion.match.how === 'payment'}
											<li class="flex flex-col gap-1.5 rounded-lg border px-3 py-2 text-sm">
												<div class="flex flex-wrap items-center gap-2">
													<span class="font-medium">{b.kinds[suggestion.kind]}</span>
													{#if suggestion.certain}<Badge>{b.certain}</Badge>{/if}
												</div>
												<p class="break-words">{about(suggestion)}</p>
												{#if payment}
													<ul class="text-muted-foreground">
														{#each suggestion.invoices as invoice (invoice.id)}
															<li>
																{invoice.number}: {b.open(showApi(invoice.open))}
																{invoice.currency}{invoice.due
																	? `, ${b.due.toLowerCase()} ${invoice.due}`
																	: ''}
															</li>
														{/each}
													</ul>
													<p class="text-xs text-muted-foreground">
														{[
															...suggestion.by.map((one) => b.by[one]),
															...(suggestion.rounding && fromApi(suggestion.rounding) !== zero
																? [b.rounding(showApi(suggestion.rounding))]
																: []),
															...(suggestion.exchange && fromApi(suggestion.exchange) !== zero
																? [b.exchange(showApi(suggestion.exchange))]
																: [])
														].join('; ')}
													</p>
												{/if}
												{#if suggestion.match.entry}
													<ul
														class="font-mono text-xs text-muted-foreground"
														aria-label={b.entryLines}
													>
														{#each suggestion.match.entry.lines as entryLine, row (row)}
															<li>{numberOf(entryLine.account)} {showApi(entryLine.amount)}</li>
														{/each}
													</ul>
												{/if}
												<div class="flex flex-wrap items-center gap-2">
													<Button
														type="button"
														size="sm"
														disabled={busy || (payment && !mayPay)}
														aria-label={b.acceptOf(
															`${b.kinds[suggestion.kind]}, ${about(suggestion)}`
														)}
														onclick={() => send(suggestion.match, b.accepted)}
													>
														{b.accept}
													</Button>
													{#if suggestion.match.entry && books}
														<Button
															type="button"
															variant="ghost"
															size="sm"
															aria-label={b.changeOf(
																`${b.kinds[suggestion.kind]}, ${about(suggestion)}`
															)}
															onclick={() => changeFirst(shown, suggestion)}
														>
															{b.change}
														</Button>
													{/if}
													{#if payment && !mayPay}
														<span class="text-xs text-muted-foreground">{b.needsIssue}</span>
													{/if}
												</div>
											</li>
										{/each}
									</ul>
								{/if}
							</section>

							{#if books}
								<Tabs.Root bind:value={way}>
									<Tabs.List
										class="max-w-full flex-wrap justify-start group-data-horizontal/tabs:h-auto"
										aria-label={b.waysLabel}
									>
										<Tabs.Trigger value="enter">{b.ways.enter}</Tabs.Trigger>
										<Tabs.Trigger value="existing">{b.ways.existing}</Tabs.Trigger>
										{#if mayPay}
											<Tabs.Trigger value="invoices">{b.ways.invoices}</Tabs.Trigger>
										{/if}
										<Tabs.Trigger value="strike">{b.ways.strike}</Tabs.Trigger>
									</Tabs.List>
									<Tabs.Content value="enter" class="flex flex-col gap-3 pt-2">
										<p class="max-w-prose text-sm text-muted-foreground">{b.enterHelp}</p>
										{#key `${shown.id} ${toApi(left)} ${draftVersion}`}
											<VoucherWriter
												companyId={params.company}
												{books}
												start={suggested ??
													draftOfLine(shown, account.account, books.defaultSeries)}
												startInDate={false}
												send={(entry: Schemas['NewVoucher']) => enter(shown, entry)}
												onsaved={() => wentOn('')}
											/>
										{/key}
									</Tabs.Content>
									<Tabs.Content value="existing" class="flex flex-col gap-3 pt-2">
										<p class="max-w-prose text-sm text-muted-foreground">{b.existingHelp}</p>
										{#key `${shown.id} ${toApi(left)}`}
											<VoucherFinder
												companyId={params.company}
												series={books.series.map((one) => one.code)}
												standing={{
													account: account.account,
													amount: toApi(left < zero ? -left : left)
												}}
												skip={(voucher: Schemas['Voucher']) =>
													(voucher.bank_lines ?? []).length > 0}
												texts={b.finder}
												onchosen={(voucher: Schemas['Voucher']) =>
													send(
														{
															how: 'voucher',
															lines: [{ line: shown.id, amount: toApi(left) }],
															voucher: voucher.id
														},
														b.accepted
													)}
											/>
										{/key}
									</Tabs.Content>
									{#if mayPay}
										<Tabs.Content value="invoices" class="pt-2">
											{#key `${shown.id} ${toApi(left)}`}
												<BankInvoicePicker
													companyId={params.company}
													line={shown}
													currency={books.context.currency}
													onchosen={async (match: NewBankMatch) => {
														await createMatch(params.company, match, idempotencyKey());
														await wentOn(b.accepted);
													}}
												/>
											{/key}
										</Tabs.Content>
									{/if}
									<Tabs.Content value="strike" class="pt-2">
										<form
											class="flex max-w-prose flex-col gap-3"
											novalidate
											onsubmit={(event) => {
												event.preventDefault();
												if (!reason.trim()) {
													reasonProblem = t.errors['bank.reason-missing'];
													document.getElementById('bank-strike-reason')?.focus();
													return;
												}
												void send(
													{ how: 'struck', lines: [{ line: shown.id }], reason: reason.trim() },
													b.struck
												);
											}}
										>
											<p class="text-sm text-muted-foreground">{b.strikeHelp}</p>
											<div class="flex flex-col gap-1.5">
												<Label for="bank-strike-reason">{b.reason} *</Label>
												<Textarea
													id="bank-strike-reason"
													rows={2}
													maxlength={500}
													required
													aria-invalid={reasonProblem ? 'true' : undefined}
													aria-describedby={reasonProblem ? 'bank-strike-problem' : undefined}
													bind:value={reason}
													oninput={() => (reasonProblem = '')}
												/>
												{#if reasonProblem}
													<p id="bank-strike-problem" class="text-xs text-destructive">
														{reasonProblem}
													</p>
												{/if}
											</div>
											<div>
												<Button type="submit" variant="outline" disabled={busy}>{b.strike}</Button>
											</div>
										</form>
									</Tabs.Content>
								</Tabs.Root>
							{/if}
						{/if}
					{/if}
				</div>
			</div>
		</div>
	{/if}
</div>

{#if books}
	<BankAccountDialog
		bind:this={accountDialog}
		companyId={params.company}
		accounts={books.context.accounts}
		currency={books.context.currency}
		onsaved={async (now: BankAccount | null) => {
			toast.success(now ? b.accountDialog.saved : b.accountDialog.removed);
			if (now) wanted = now.id;
			await readAccounts();
		}}
	/>
{/if}
