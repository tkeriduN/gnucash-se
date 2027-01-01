<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The form in which a voucher is written: a date, a series and a text, and
lines with an account and an amount in debit or credit. Made to be used
without the mouse (docs/design/09-web-client.md, section 6.3):

  Tab, Shift+Tab     the next and the previous field
  Enter              the next field; in the empty account cell of the last
                     line it saves, if debit and credit are equal
  Ctrl+Enter         save, from anywhere
  arrow up, down     the same column in the line above or below
  =                  in an amount field: what is left to balance
  Alt+Insert         a new line below; Ctrl+Delete removes the line

A table of ordinary fields, not a grid with a mode for moving and one for
writing: every cell is always written in.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { tick, type Snippet } from 'svelte';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, zero } from '#lib/money.js';
	import type { VatPeriod } from '#lib/vat/periods.js';
	import {
		emptyLine,
		fieldOfServer,
		fillRest,
		isEmptyLine,
		keepLineToWriteOn,
		objectText,
		toNewVoucher,
		totals,
		validate,
		type Draft,
		type DraftContext,
		type Problem
	} from '#lib/vouchers/draft.js';
	import AccountCombobox from './account-combobox.svelte';
	import NativeSelect from './native-select.svelte';
	import VatPeriodSelect from './vat-period-select.svelte';

	let {
		companyId,
		draft = $bindable(),
		context,
		series,
		vatPeriods = [],
		onsaved,
		onconflict,
		send,
		actions
	}: {
		companyId: string;
		draft: Draft;
		context: DraftContext;
		series: readonly Schemas['Series'][];
		/** The VAT periods that have been reported, the latest first. */
		vatPeriods?: readonly VatPeriod[];
		/** Called with the voucher as the server has it, once it is saved. */
		onsaved: (voucher: Schemas['Voucher']) => void | Promise<void>;
		/** Called when the voucher is not saved because somebody else changed
		 *  it first, in place of showing that as an error. True if what the
		 *  form says can be sent again as it is: it is, once. */
		onconflict?: () => boolean | Promise<boolean>;
		/** Sends a new voucher in another way than as a voucher alone: as what
		 *  a line of a bank statement is, say. It gives the voucher that was
		 *  made, and fails as the server's answer does. */
		send?: (voucher: Schemas['NewVoucher']) => Promise<Schemas['Voucher']>;
		/** More buttons beside "save". */
		actions?: Snippet;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);

	/* The accounts to choose among: those that take entries and are not
	 * hidden, and whatever the voucher already has lines on. */
	const selectable = $derived.by(() => {
		const used = new Set(draft.lines.map((line) => line.account));
		return [...context.accounts.values()]
			.filter((account) => !account.placeholder && (!account.hidden || used.has(account.id)))
			.sort(
				(x, y) =>
					x.number.localeCompare(y.number, 'sv', { numeric: true }) ||
					x.name.localeCompare(y.name, 'sv')
			);
	});
	const currencyOf = (line: { account: string }) => context.accounts.get(line.account)?.currency;
	const isForeign = (line: { account: string }) => {
		const currency = currencyOf(line);
		return currency !== undefined && currency !== context.currency;
	};
	const anyForeign = $derived(draft.lines.some(isForeign));

	const sums = $derived(totals(draft));
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const differenceText = $derived(
		sums.difference === zero
			? v.balanced
			: sums.difference > zero
				? v.debitLarger(show(sums.difference))
				: v.creditLarger(show(-sums.difference))
	);
	/* Read out when an amount field is left, not at every key. */
	let announced = $state('');

	const lockedDate = $derived(
		context.lockDate !== '' &&
			/^\d{4}-\d{2}-\d{2}$/.test(draft.date) &&
			draft.date <= context.lockDate
	);

	$effect(() => {
		keepLineToWriteOn(draft);
	});

	/* --- What is wrong ------------------------------------------------- */

	let problems = $state<Problem[]>([]);
	let failure = $state('');
	let saving = $state(false);
	let form = $state<HTMLFormElement>();

	const invalid = (field: string) => problems.some((problem) => problem.field === field);
	const described = (field: string) => {
		const index = problems.findIndex((problem) => problem.field === field);
		return index < 0 ? undefined : `voucher-problem-${index}`;
	};

	function problemText(
		problem: Problem | { field: string; code: string; message: string }
	): string {
		const message =
			'message' in problem
				? problem.message
				: problem.code in v.problems
					? v.problems[problem.code as keyof typeof v.problems]
					: i18n.error(problem.code);
		const match = /^lines\[(\d+)\]/.exec(problem.field);
		if (!match) return message;
		const row = draft.lines.findIndex((line) => line.key === Number(match[1])) + 1;
		return row > 0 ? v.problemOnRow(row, message) : message;
	}
	/* Problems that the server found carry its own text. */
	let serverMessages = $state<Record<string, string>>({});

	async function focusField(field: string) {
		await tick();
		const selector = `[data-field="${CSS.escape(field)}"]`;
		const target =
			form?.querySelector<HTMLElement>(selector) ??
			form?.querySelector<HTMLElement>('[aria-invalid="true"]') ??
			form?.querySelector<HTMLElement>('[data-field]');
		target?.focus();
		if (target instanceof HTMLInputElement) target.select();
	}

	/* --- Saving -------------------------------------------------------- */

	function commitDate() {
		const parsed = parseDateInput(draft.date, lastDate);
		if (parsed) {
			draft.date = parsed;
			lastDate = parsed;
		}
	}
	/* What short forms of a date are read against. */
	let lastDate = /^\d{4}-\d{2}-\d{2}$/.test(draft.date) ? draft.date : today();

	/** Save the voucher, as the button does. True if it was saved; false if
	 *  something is wrong with it, or if one is being saved already. */
	export function save(): Promise<boolean> {
		return attempt(true);
	}

	async function attempt(again: boolean): Promise<boolean> {
		if (saving) return false;
		commitDate();
		failure = '';
		serverMessages = {};
		problems = validate(draft, context);
		if (problems.length > 0) {
			const first = problems.find((problem) => problem.field !== 'lines') ?? problems[0];
			await focusField(
				first.field === 'lines' ? `lines[${draft.lines[0].key}].account` : first.field
			);
			return false;
		}
		const { voucher, keys } = toNewVoucher(draft, context);
		saving = true;
		try {
			const saved = draft.id
				? await unwrap(
						api.PUT('/companies/{company}/vouchers/{voucher}', {
							params: {
								path: { company: companyId, voucher: draft.id },
								header: { 'If-Match': `"${draft.etag ?? ''}"` }
							},
							body: voucher
						})
					)
				: send
					? await send(voucher)
					: await unwrap(
							api.POST('/companies/{company}/vouchers', {
								params: {
									path: { company: companyId },
									header: { 'Idempotency-Key': idempotencyKey() }
								},
								body: voucher
							})
						);
			await onsaved(saved);
			return true;
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict && draft.id && onconflict) {
				saving = false;
				return (await onconflict()) && again ? attempt(false) : false;
			}
			if (problem.field) {
				// The server's word about one of the fields: shown on that field.
				const field = fieldOfServer(problem.field, draft, keys);
				problems = [{ field, code: 'voucher.unbalanced' }];
				serverMessages = { [field]: problem.message };
				await focusField(field === 'lines' ? `lines[${draft.lines[0].key}].account` : field);
			} else failure = problem.message;
			return false;
		} finally {
			saving = false;
		}
	}

	/** Put the focus on the button that saves: Enter then saves. */
	export async function focusSave() {
		await tick();
		form?.querySelector<HTMLElement>('button[type="submit"]')?.focus();
	}

	/* --- The keyboard -------------------------------------------------- */

	function fieldsInOrder(): HTMLElement[] {
		return [...(form?.querySelectorAll<HTMLElement>('[data-field]:not(:disabled)') ?? [])];
	}

	function rowOf(target: HTMLElement): number {
		return target.dataset.row === undefined ? -1 : Number(target.dataset.row);
	}

	async function focusCell(row: number, column: string) {
		await tick();
		const key = draft.lines[row]?.key;
		if (key === undefined) return;
		const target = form?.querySelector<HTMLElement>(
			`[data-field="${CSS.escape(`lines[${key}].${column}`)}"]:not(:disabled)`
		);
		target?.focus();
		if (target instanceof HTMLInputElement) target.select();
	}

	async function onkeydown(event: KeyboardEvent) {
		const target = event.target;
		if (!(target instanceof HTMLElement) || target.dataset.field === undefined) return;
		const row = rowOf(target);
		const column = target.dataset.column ?? '';

		if (event.key === 'Enter') {
			event.preventDefault();
			if (event.ctrlKey || event.metaKey) return void save();
			if (target.dataset.field === 'date') commitDate();
			// From the empty account cell of the last line: the voucher is done.
			const last = row === draft.lines.length - 1;
			if (
				column === 'account' &&
				last &&
				isEmptyLine(draft.lines[row]) &&
				target instanceof HTMLInputElement &&
				target.value.trim() === '' &&
				sums.difference === zero &&
				sums.debit > zero
			)
				return void save();
			await tick();
			const fields = fieldsInOrder();
			const next = fields[fields.indexOf(target) + 1];
			next?.focus();
			if (next instanceof HTMLInputElement) next.select();
			return;
		}
		if (row < 0) return;

		if ((event.key === 'ArrowUp' || event.key === 'ArrowDown') && !event.altKey && !event.ctrlKey) {
			const to = row + (event.key === 'ArrowUp' ? -1 : 1);
			if (to >= 0 && to < draft.lines.length) {
				event.preventDefault();
				await focusCell(to, column);
			}
		} else if (event.key === '=' && (column === 'debit' || column === 'credit')) {
			event.preventDefault();
			if (fillRest(draft, row)) {
				announced = differenceText;
				await focusCell(row, draft.lines[row].credit ? 'credit' : 'debit');
			}
		} else if (event.key === 'Insert' && event.altKey) {
			event.preventDefault();
			draft.lines.splice(row + 1, 0, emptyLine());
			await focusCell(row + 1, 'account');
		} else if (event.key === 'Delete' && event.ctrlKey) {
			event.preventDefault();
			await removeLine(row, column);
		}
	}

	async function removeLine(row: number, column = 'account') {
		draft.lines.splice(row, 1);
		while (draft.lines.length < 2) draft.lines.push(emptyLine());
		await focusCell(Math.min(row, draft.lines.length - 1), column);
	}

	/* What was wrong with a field is taken away when the field is written
	 * in; it is looked at again when the voucher is saved. */
	function oninput(event: Event) {
		const target = event.target;
		if (!(target instanceof HTMLElement) || target.dataset.field === undefined) return;
		const field = target.dataset.field;
		if (problems.length > 0)
			problems = problems.filter((problem) => problem.field !== field && problem.field !== 'lines');
		failure = '';
	}

	function onfocusout(event: FocusEvent) {
		const target = event.target;
		if (!(target instanceof HTMLElement)) return;
		if (target.dataset.field === 'date') commitDate();
		const column = target.dataset.column;
		if (column === 'debit' || column === 'credit') announced = differenceText;
	}
</script>

<!-- The keys are handled here for the fields inside, which are what has the focus. -->
<!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
<form
	bind:this={form}
	class="flex flex-col gap-4"
	novalidate
	aria-describedby="voucher-form-help"
	onsubmit={(event) => {
		event.preventDefault();
		void save();
	}}
	{onkeydown}
	{oninput}
	{onfocusout}
>
	<p id="voucher-form-help" class="text-sm text-muted-foreground">{v.formDescription}</p>

	{#if problems.length > 0 || failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{v.problemsTitle}</Alert.Title>
			<Alert.Description>
				{#if failure}<p>{failure}</p>{/if}
				<ul class="list-inside list-disc">
					{#each problems as problem, index (index)}
						<li id="voucher-problem-{index}">
							{serverMessages[problem.field]
								? problemText({ ...problem, message: serverMessages[problem.field] })
								: problemText(problem)}
						</li>
					{/each}
				</ul>
			</Alert.Description>
		</Alert.Root>
	{/if}

	<div class="grid gap-4 sm:grid-cols-[10rem_14rem_1fr]">
		<div class="flex flex-col gap-1.5">
			<Label for="voucher-date">{v.date} *</Label>
			<Input
				id="voucher-date"
				name="date"
				data-field="date"
				class="font-mono"
				autocomplete="off"
				spellcheck="false"
				required
				aria-invalid={invalid('date') ? 'true' : undefined}
				aria-describedby="voucher-date-help {described('date') ?? ''}"
				bind:value={draft.date}
			/>
			<p id="voucher-date-help" class="text-xs text-muted-foreground">
				{#if lockedDate}
					<span class="font-medium text-warning">{v.locked(context.lockDate)}</span>
				{:else}
					{v.dateHelp}
				{/if}
			</p>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="voucher-series">{v.series}</Label>
			<NativeSelect
				id="voucher-series"
				name="series"
				data-field="series"
				aria-invalid={invalid('series') ? 'true' : undefined}
				aria-describedby={described('series')}
				bind:value={draft.series}
			>
				{#each series as one (one.code)}
					<option value={one.code}>
						{one.description ? `${one.code} – ${one.description}` : one.code}
					</option>
				{/each}
			</NativeSelect>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="voucher-text">{v.text}</Label>
			<Input
				id="voucher-text"
				name="text"
				data-field="text"
				autocomplete="off"
				maxlength={1000}
				aria-invalid={invalid('text') ? 'true' : undefined}
				aria-describedby={described('text')}
				bind:value={draft.text}
			/>
		</div>
	</div>

	<!-- Positioned, so that what is hidden for the eye in the table stays inside the frame
	     when the table scrolls in it, and does not widen the page. -->
	<div class="relative overflow-x-auto rounded-lg border">
		<table class="w-full text-sm">
			<caption class="sr-only">{v.linesCaption}</caption>
			<thead class="bg-muted/50 text-left">
				<tr class="border-b">
					<th scope="col" class="w-10 px-2 py-2 font-medium">
						<span class="sr-only">{v.row}</span>
					</th>
					<th scope="col" id="voucher-col-account" class="w-32 px-2 py-2 font-medium">
						{v.account}
					</th>
					<th scope="col" class="px-2 py-2 font-medium">{v.accountName}</th>
					<th scope="col" id="voucher-col-debit" class="amount w-36 px-2 py-2 font-medium">
						{t.common.debit}
					</th>
					<th scope="col" id="voucher-col-credit" class="amount w-36 px-2 py-2 font-medium">
						{t.common.credit}
					</th>
					{#if anyForeign}
						<th scope="col" id="voucher-col-foreign" class="amount w-36 px-2 py-2 font-medium">
							{v.foreign}
						</th>
					{/if}
					<th scope="col" id="voucher-col-text" class="px-2 py-2 font-medium">{v.lineText}</th>
					<th scope="col" class="w-10 px-2 py-2">
						<span class="sr-only">{t.accounts.actions}</span>
					</th>
				</tr>
			</thead>
			<tbody>
				{#each draft.lines as line, row (line.key)}
					{@const at = `lines[${line.key}]`}
					{@const account = context.accounts.get(line.account)}
					<tr class="border-b last:border-b-0">
						<th
							scope="row"
							id="voucher-row-{line.key}"
							class="px-2 font-normal text-muted-foreground"
						>
							<span class="sr-only">{v.row}</span>
							{row + 1}
						</th>
						<td class="p-1">
							<AccountCombobox
								id="voucher-account-{line.key}"
								accounts={selectable}
								emptyText={v.noAccount}
								labelledby="voucher-col-account voucher-row-{line.key}"
								describedby={described(`${at}.account`)}
								invalid={invalid(`${at}.account`)}
								data-field="{at}.account"
								data-column="account"
								data-row={row}
								bind:value={line.account}
							/>
						</td>
						<td class="max-w-0 truncate px-2" title={account?.name}>
							{account?.name ?? ''}
							{#if account && isForeign(line)}
								<span class="text-xs text-muted-foreground">({account.currency})</span>
							{/if}
						</td>
						{#each ['debit', 'credit'] as const as column (column)}
							<td class="p-1">
								<Input
									class="amount"
									inputmode="decimal"
									autocomplete="off"
									aria-labelledby="voucher-col-{column} voucher-row-{line.key}"
									aria-invalid={invalid(`${at}.${column}`) ? 'true' : undefined}
									aria-describedby={described(`${at}.${column}`)}
									data-field="{at}.{column}"
									data-column={column}
									data-row={row}
									bind:value={line[column]}
								/>
							</td>
						{/each}
						{#if anyForeign}
							<td class="p-1">
								<Input
									class="amount"
									inputmode="decimal"
									autocomplete="off"
									disabled={!isForeign(line)}
									aria-labelledby="voucher-col-foreign voucher-row-{line.key}"
									aria-invalid={invalid(`${at}.foreign`) ? 'true' : undefined}
									aria-describedby={described(`${at}.foreign`)}
									data-field="{at}.foreign"
									data-column="foreign"
									data-row={row}
									bind:value={line.foreign}
								/>
							</td>
						{/if}
						<td class="p-1">
							<Input
								autocomplete="off"
								maxlength={1000}
								aria-labelledby="voucher-col-text voucher-row-{line.key}"
								data-field="{at}.text"
								data-column="text"
								data-row={row}
								bind:value={line.text}
							/>
							{#each line.objects ?? [] as object, index (index)}
								<div class="px-2.5 pt-1 text-xs text-muted-foreground">{objectText(object)}</div>
							{/each}
						</td>
						<td class="p-1">
							<Button
								type="button"
								variant="ghost"
								size="icon-sm"
								tabindex={-1}
								aria-label={v.removeLine(row + 1)}
								onclick={() => removeLine(row)}
							>
								<XIcon aria-hidden="true" />
							</Button>
						</td>
					</tr>
				{/each}
			</tbody>
			<tfoot class="bg-muted/50 font-medium">
				<tr class="border-t">
					<th scope="row" colspan="3" class="px-2 py-2 text-left font-medium">{v.sum}</th>
					<td class="amount px-3 py-2" data-testid="sum-debit">{show(sums.debit)}</td>
					<td class="amount px-3 py-2" data-testid="sum-credit">{show(sums.credit)}</td>
					<td colspan={anyForeign ? 3 : 2}></td>
				</tr>
			</tfoot>
		</table>
	</div>

	{#if vatPeriods.length > 0 || draft.vatPeriod}
		<VatPeriodSelect
			id="voucher-vat-period"
			data-field="vat_period"
			periods={vatPeriods}
			problem={invalid('vat_period') ? serverMessages.vat_period : ''}
			bind:value={() => draft.vatPeriod ?? '', (period) => (draft.vatPeriod = period)}
		/>
	{/if}

	<div class="flex flex-wrap items-center gap-3">
		<Button type="submit" disabled={saving}>{v.save}</Button>
		<Button
			type="button"
			variant="outline"
			onclick={async () => {
				draft.lines.push(emptyLine());
				await focusCell(draft.lines.length - 1, 'account');
			}}
		>
			<PlusIcon aria-hidden="true" />
			{v.addLine}
		</Button>
		{@render actions?.()}
		<!-- What is seen follows every key; what is read out is said once an
		     amount field is left. -->
		<p
			class={sums.difference === zero
				? 'ml-auto text-sm text-muted-foreground'
				: 'ml-auto text-sm font-medium text-destructive'}
			aria-hidden="true"
			data-testid="difference"
		>
			{differenceText}
		</p>
		<p class="sr-only" role="status">{announced}</p>
	</div>
</form>
