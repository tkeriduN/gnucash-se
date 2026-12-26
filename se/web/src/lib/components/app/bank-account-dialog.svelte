<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An account at a bank: what it is called, which account of the books it is,
and what the bank calls it. One that no statement has been read in for can
be removed here; another one is hidden.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { api, idempotencyKey, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import type { BankAccount } from '#lib/bank/bank.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { DraftAccount } from '#lib/vouchers/draft.js';
	import AccountCombobox from './account-combobox.svelte';
	import TextField from './text-field.svelte';

	type Props = {
		companyId: string;
		/** The accounts of the books. */
		accounts: ReadonlyMap<string, DraftAccount>;
		/** The company's currency: an account at a bank is in it. */
		currency: string;
		/** Called with the account as it is then, or with nothing when it is
		 *  gone. */
		onsaved: (account: BankAccount | null, was: BankAccount | null) => void | Promise<void>;
	};
	let { companyId, accounts, currency, onsaved }: Props = $props();

	const t = $derived(i18n.t);
	const b = $derived(t.bank.accountDialog);

	let open = $state(false);
	let was = $state<BankAccount | null>(null);
	let name = $state('');
	let account = $state('');
	let bank = $state('');
	let number = $state('');
	let hidden = $state(false);
	let problems = $state<Record<string, string>>({});
	let failure = $state('');
	let saving = $state(false);

	const selectable = $derived(
		[...accounts.values()]
			.filter(
				(one) =>
					one.id === was?.account ||
					(!one.placeholder && !one.hidden && (one.currency ?? currency) === currency)
			)
			.sort((x, y) => x.number.localeCompare(y.number, 'sv', { numeric: true }))
	);

	export function openWith(which: BankAccount | null) {
		was = which;
		name = which?.name ?? '';
		account = which?.account ?? '';
		bank = which?.bank ?? '';
		number = which?.number ?? '';
		hidden = which?.hidden ?? false;
		problems = {};
		failure = '';
		open = true;
	}

	const fields: Record<string, string> = {
		name: 'bank-account-name',
		account: 'bank-account-account',
		number: 'bank-account-number'
	};

	async function refuse(field: string, problem: string) {
		problems = { [field]: problem };
		await tick();
		document.getElementById(fields[field])?.focus();
	}

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		failure = '';
		problems = {};
		if (!name.trim()) return refuse('name', t.errors['bank.name-missing']);
		if (!account) return refuse('account', b.accountMissing);
		const body = {
			name: name.trim(),
			account,
			...(bank.trim() && { bank: bank.trim() }),
			...(number.trim() && { number: number.trim() }),
			...(hidden && { hidden: true })
		};
		saving = true;
		try {
			const now = was
				? await unwrap(
						api.PUT('/companies/{company}/bank-accounts/{bank_account}', {
							params: {
								path: { company: companyId, bank_account: was.id },
								header: { 'If-Match': `"${was.etag}"` }
							},
							body
						})
					)
				: await unwrap(
						api.POST('/companies/{company}/bank-accounts', {
							params: {
								path: { company: companyId },
								header: { 'Idempotency-Key': idempotencyKey() }
							},
							body
						})
					);
			open = false;
			await onsaved(now, was);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field && problem.field in fields) await refuse(problem.field, problem.message);
			else failure = problem.message;
		} finally {
			saving = false;
		}
	}

	async function remove() {
		if (saving || !was) return;
		failure = '';
		saving = true;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/bank-accounts/{bank_account}', {
					params: {
						path: { company: companyId, bank_account: was.id },
						header: { 'If-Match': `"${was.etag}"` }
					}
				})
			);
			open = false;
			await onsaved(null, was);
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			saving = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{was ? b.editTitle : b.newTitle}</Dialog.Title>
			<Dialog.Description>{b.description}</Dialog.Description>
		</Dialog.Header>
		<form id="bank-account-form" class="flex flex-col gap-4" novalidate onsubmit={submit}>
			<TextField
				id="bank-account-name"
				label={b.name}
				help={b.nameHelp}
				problem={problems.name}
				required
				maxlength={100}
				bind:value={name}
				oninput={() => (problems = {})}
			/>
			<div class="flex flex-col gap-1.5">
				<Label id="bank-account-account-label" for="bank-account-account">
					{b.bookAccount} *
				</Label>
				<!-- Enter takes the account in the list; it does not send the form. -->
				<!-- svelte-ignore a11y_no_static_element_interactions -->
				<div
					class="flex items-center gap-3"
					onkeydown={(event) => {
						if (event.key === 'Enter' && !event.ctrlKey && !event.metaKey) event.preventDefault();
					}}
				>
					<AccountCombobox
						id="bank-account-account"
						accounts={selectable}
						emptyText={b.noAccount}
						labelledby="bank-account-account-label"
						describedby={problems.account
							? 'bank-account-account-problem bank-account-account-help'
							: 'bank-account-account-help'}
						invalid={Boolean(problems.account)}
						class="w-28"
						bind:value={account}
					/>
					<span class="min-w-0 truncate text-sm">{accounts.get(account)?.name ?? ''}</span>
				</div>
				{#if problems.account}
					<p id="bank-account-account-problem" class="text-xs text-destructive">
						{problems.account}
					</p>
				{/if}
				<p id="bank-account-account-help" class="text-xs text-muted-foreground">
					{b.bookAccountHelp}
				</p>
			</div>
			<TextField id="bank-account-bank" label={b.bankName} maxlength={60} bind:value={bank} />
			<TextField
				id="bank-account-number"
				label={b.number}
				help={b.numberHelp}
				problem={problems.number}
				maxlength={40}
				inputClass="font-mono"
				spellcheck="false"
				bind:value={number}
				oninput={() => (problems = {})}
			/>
			{#if was}
				<label class="flex items-center gap-2 text-sm">
					<Checkbox bind:checked={hidden} />
					{b.hidden}
				</label>
			{/if}
			{#if failure}
				<Alert.Root variant="destructive">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			{#if was && was.statements === 0}
				<Button
					type="button"
					variant="ghost"
					class="text-destructive sm:mr-auto"
					disabled={saving}
					onclick={remove}
				>
					{b.remove}
				</Button>
			{/if}
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="bank-account-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
