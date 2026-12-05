<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A voucher template, written or changed: its name, and for each line an
account and where the line gets its amount (a fixed amount, a percentage
of what the template is used with, or the rest). Opened by whoever owns
it, with openWith().
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { DraftAccount } from '#lib/vouchers/draft.js';
	import {
		emptyForm,
		emptyFormLine,
		formFieldOfServer,
		formOf,
		longestName,
		toNewTemplate,
		validateTemplate,
		type Template,
		type TemplateForm
	} from '#lib/vouchers/templates.js';
	import AccountCombobox from './account-combobox.svelte';
	import NativeSelect from './native-select.svelte';

	let {
		companyId,
		accounts,
		series,
		onsaved,
		onconflict
	}: {
		companyId: string;
		accounts: ReadonlyMap<string, DraftAccount>;
		series: readonly Schemas['Series'][];
		/** Called with the template as the server has it, once it is saved. */
		onsaved: (template: Template) => void | Promise<void>;
		/** Someone else changed the template first: what is shown is out of date. */
		onconflict?: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.templates);

	let open = $state(false);
	let editing = $state<Template | null>(null);
	let form = $state<TemplateForm>(emptyForm());

	type Shown = { field: string; message: string };
	let problems = $state<Shown[]>([]);
	let failure = $state('');
	let saving = $state(false);

	/** Open the dialog: to change @a template, or for a new one that
	 *  starts from @a start (or from nothing). */
	export function openWith(template: Template | null, start?: TemplateForm) {
		editing = template;
		form = template ? formOf(template) : (start ?? emptyForm());
		problems = [];
		failure = '';
		open = true;
	}

	/* The accounts to choose among: those that take entries and are not
	 * hidden, and whatever the template already has lines on. */
	const selectable = $derived.by(() => {
		const used = new Set(form.lines.map((line) => line.account));
		return [...accounts.values()]
			.filter((account) => !account.placeholder && (!account.hidden || used.has(account.id)))
			.sort(
				(x, y) =>
					x.number.localeCompare(y.number, 'sv', { numeric: true }) ||
					x.name.localeCompare(y.name, 'sv')
			);
	});

	const invalid = (field: string) => problems.some((problem) => problem.field === field);
	const described = (field: string) => {
		const index = problems.findIndex((problem) => problem.field === field);
		return index < 0 ? undefined : `template-problem-${index}`;
	};

	function onRow(problem: Shown): string {
		const match = /^lines\[(\d+)\]/.exec(problem.field);
		if (!match) return problem.message;
		const row = form.lines.findIndex((line) => line.key === Number(match[1])) + 1;
		return row > 0 ? t.vouchers.problemOnRow(row, problem.message) : problem.message;
	}

	/** One line takes the rest: choosing it on a line takes it from the
	 *  line that had it. */
	function shareChosen(key: number) {
		const chosen = form.lines.find((line) => line.key === key);
		if (chosen?.share !== 'rest') return;
		chosen.value = '';
		for (const line of form.lines)
			if (line.key !== key && line.share === 'rest') line.share = 'percent';
	}

	async function focusFirstProblem() {
		await tick();
		const first = document.querySelector<HTMLElement>('#template-form [aria-invalid="true"]');
		(first ?? document.getElementById('template-problems'))?.focus();
	}

	async function addLine() {
		const line = emptyFormLine();
		form.lines.push(line);
		await tick();
		document.getElementById(`template-account-${line.key}`)?.focus();
	}

	async function save() {
		if (saving) return;
		failure = '';
		problems = validateTemplate(form).map((problem) => ({
			field: problem.field,
			message: m.problems[problem.code]
		}));
		if (problems.length > 0) return focusFirstProblem();

		const { template, keys } = toNewTemplate(form);
		saving = true;
		try {
			const saved = editing
				? await unwrap(
						api.PUT('/companies/{company}/voucher-templates/{template}', {
							params: {
								path: { company: companyId, template: editing.id },
								header: { 'If-Match': `"${editing.etag}"` }
							},
							body: template
						})
					)
				: await unwrap(
						api.POST('/companies/{company}/voucher-templates', {
							params: {
								path: { company: companyId },
								header: { 'Idempotency-Key': idempotencyKey() }
							},
							body: template
						})
					);
			toast.success(editing ? m.saved(saved.name) : m.added(saved.name));
			open = false;
			await onsaved(saved);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				// Someone else was first: show what is there now.
				open = false;
				toast.error(problem.message);
				await onconflict?.();
			} else if (problem.field) {
				problems = [{ field: formFieldOfServer(problem.field, keys), message: problem.message }];
				await focusFirstProblem();
			} else failure = problem.message;
		} finally {
			saving = false;
		}
	}

	function onkeydown(event: KeyboardEvent) {
		if (event.key !== 'Enter' || event.isComposing) return;
		if (event.ctrlKey || event.metaKey) {
			event.preventDefault();
			void save();
			return;
		}
		// In the account field Enter takes the account; it does not save.
		const target = event.target;
		if (target instanceof HTMLElement && target.getAttribute('role') === 'combobox')
			event.preventDefault();
	}

	/* What was wrong with a field is taken away when the field is changed;
	 * it is looked at again when the template is saved. */
	function oninput(event: Event) {
		const target = event.target;
		if (!(target instanceof HTMLElement) || target.dataset.field === undefined) return;
		const field = target.dataset.field;
		if (problems.length > 0)
			problems = problems.filter((problem) => problem.field !== field && problem.field !== 'lines');
		failure = '';
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-5xl">
		<Dialog.Header>
			<Dialog.Title>{editing ? m.editTitle(editing.name) : m.addTitle}</Dialog.Title>
			<Dialog.Description>{m.formDescription}</Dialog.Description>
		</Dialog.Header>
		<!-- The keys are handled here for the fields inside, which are what has the focus. -->
		<!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
		<form
			id="template-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
			{onkeydown}
			{oninput}
			onchange={oninput}
		>
			{#if problems.length > 0 || failure}
				<!-- Read out when it appears; the focus goes here when no field is to blame. -->
				<div id="template-problems" tabindex="-1">
					<Alert.Root variant="destructive" role="alert">
						<Alert.Title>{m.problemsTitle}</Alert.Title>
						<Alert.Description>
							{#if failure}<p>{failure}</p>{/if}
							<ul class="list-inside list-disc">
								{#each problems as problem, index (index)}
									<li id="template-problem-{index}">{onRow(problem)}</li>
								{/each}
							</ul>
						</Alert.Description>
					</Alert.Root>
				</div>
			{/if}

			<div class="grid gap-4 sm:grid-cols-[2fr_3fr_1fr]">
				<div class="flex flex-col gap-1.5">
					<Label for="template-name">{m.name} *</Label>
					<Input
						id="template-name"
						name="name"
						required
						autocomplete="off"
						maxlength={longestName}
						aria-invalid={invalid('name') ? 'true' : undefined}
						aria-describedby="template-name-help {described('name') ?? ''}"
						data-field="name"
						bind:value={form.name}
					/>
					<p id="template-name-help" class="text-xs text-muted-foreground">{m.nameHelp}</p>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="template-text">{m.text}</Label>
					<Input
						id="template-text"
						name="text"
						autocomplete="off"
						maxlength={1000}
						aria-invalid={invalid('text') ? 'true' : undefined}
						aria-describedby={described('text')}
						data-field="text"
						bind:value={form.text}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="template-series">{m.series}</Label>
					<NativeSelect
						id="template-series"
						name="series"
						aria-invalid={invalid('series') ? 'true' : undefined}
						aria-describedby={described('series')}
						data-field="series"
						bind:value={form.series}
					>
						<option value="">{m.defaultSeries}</option>
						{#each series as one (one.code)}
							<option value={one.code}>{one.code}</option>
						{/each}
					</NativeSelect>
				</div>
			</div>

			<!-- A wide table scrolls inside its own frame. -->
			<div class="overflow-x-auto rounded-lg border">
				<table class="w-full min-w-[52rem] table-fixed text-sm">
					<caption class="sr-only">{m.linesCaption}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="w-10 px-2 py-2 font-medium">{m.row}</th>
							<th scope="col" id="template-col-account" class="w-28 px-2 py-2 font-medium">
								{m.account}
							</th>
							<th scope="col" class="px-2 py-2 font-medium">{m.accountName}</th>
							<th scope="col" id="template-col-share" class="w-36 px-2 py-2 font-medium">
								{m.share}
							</th>
							<th scope="col" id="template-col-side" class="w-28 px-2 py-2 font-medium">
								{m.side}
							</th>
							<th scope="col" id="template-col-value" class="amount w-32 px-2 py-2 font-medium">
								{m.value}
							</th>
							<th scope="col" id="template-col-text" class="w-48 px-2 py-2 font-medium">
								{m.lineText}
							</th>
							<th scope="col" class="w-10 px-2 py-2">
								<span class="sr-only">{t.accounts.actions}</span>
							</th>
						</tr>
					</thead>
					<tbody>
						{#each form.lines as line, row (line.key)}
							{@const at = `lines[${line.key}]`}
							{@const account = accounts.get(line.account)}
							<tr class="border-b last:border-b-0">
								<th
									scope="row"
									id="template-row-{line.key}"
									class="px-2 font-normal text-muted-foreground"
								>
									<span class="sr-only">{m.row}</span>
									{row + 1}
								</th>
								<td class="p-1">
									<AccountCombobox
										id="template-account-{line.key}"
										accounts={selectable}
										emptyText={t.vouchers.noAccount}
										labelledby="template-col-account template-row-{line.key}"
										describedby={described(`${at}.account`)}
										invalid={invalid(`${at}.account`)}
										data-field="{at}.account"
										bind:value={line.account}
									/>
								</td>
								<td class="max-w-0 truncate px-2" title={account?.name}>{account?.name ?? ''}</td>
								<td class="p-1">
									<NativeSelect
										aria-labelledby="template-col-share template-row-{line.key}"
										data-field="{at}.share"
										bind:value={line.share}
										onchange={() => shareChosen(line.key)}
									>
										<option value="amount">{m.shares.amount}</option>
										<option value="percent">{m.shares.percent}</option>
										<option value="rest">{m.shares.rest}</option>
									</NativeSelect>
								</td>
								<td class="p-1">
									<NativeSelect
										aria-labelledby="template-col-side template-row-{line.key}"
										disabled={line.share === 'rest'}
										data-field="{at}.side"
										bind:value={line.side}
									>
										<option value="debit">{t.common.debit}</option>
										<option value="credit">{t.common.credit}</option>
									</NativeSelect>
								</td>
								<td class="p-1">
									<Input
										class="amount"
										inputmode="decimal"
										autocomplete="off"
										disabled={line.share === 'rest'}
										aria-labelledby="template-col-value template-row-{line.key}"
										aria-invalid={invalid(`${at}.value`) ? 'true' : undefined}
										aria-describedby={described(`${at}.value`)}
										data-field="{at}.value"
										bind:value={line.value}
									/>
								</td>
								<td class="p-1">
									<Input
										autocomplete="off"
										maxlength={1000}
										aria-labelledby="template-col-text template-row-{line.key}"
										data-field="{at}.text"
										bind:value={line.text}
									/>
								</td>
								<td class="p-1">
									<Button
										type="button"
										variant="ghost"
										size="icon-sm"
										aria-label={m.removeLine(row + 1)}
										onclick={() => {
											form.lines.splice(row, 1);
											problems = [];
										}}
									>
										<XIcon aria-hidden="true" />
									</Button>
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
			<div>
				<Button type="button" variant="outline" onclick={addLine}>
					<PlusIcon aria-hidden="true" />
					{m.addLine}
				</Button>
			</div>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="template-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
