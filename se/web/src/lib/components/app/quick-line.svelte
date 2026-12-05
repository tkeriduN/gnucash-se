<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A whole voucher typed on one line (src/lib/vouchers/quick-line.ts). The
line is read while it is typed and shown as the voucher it would be;
Enter puts it in the table, Ctrl+Enter saves it at once.
-->
<script lang="ts">
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, zero } from '#lib/money.js';
	import type { Draft, DraftContext } from '#lib/vouchers/draft.js';
	import { applyQuickLine, parseQuickLine, type QuickProblem } from '#lib/vouchers/quick-line.js';
	import type { Template } from '#lib/vouchers/templates.js';

	let {
		draft = $bindable(),
		context,
		templates = [],
		onapplied,
		onsave
	}: {
		draft: Draft;
		context: DraftContext;
		/** The voucher templates that "/name amount" chooses among. */
		templates?: readonly Template[];
		/** The line is in the table: the voucher is there to look at. */
		onapplied: () => void | Promise<void>;
		/** The line is in the table and is to be saved as it is. */
		onsave: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const q = $derived(t.quick);

	let text = $state('');
	/* Said out loud only when the line was asked to be taken and could not be. */
	let refused = $state(false);

	const base = $derived(/^\d{4}-\d{2}-\d{2}$/.test(draft.date) ? draft.date : today());
	const quick = $derived(
		text.trim() === '' ? null : parseQuickLine(text, base, context, templates)
	);
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const problemText = (problem: QuickProblem) => q.problems[problem.code](problem.part);

	async function onkeydown(event: KeyboardEvent) {
		if (event.key !== 'Enter') return;
		event.preventDefault();
		if (!quick) return;
		if (quick.problems.length > 0) {
			refused = true;
			return;
		}
		applyQuickLine(draft, quick);
		text = '';
		refused = false;
		if (event.ctrlKey || event.metaKey) await onsave();
		else await onapplied();
	}
</script>

<div class="flex flex-col gap-1.5">
	<Label for="quick-line">{q.label}</Label>
	<Input
		id="quick-line"
		class="font-mono"
		autocomplete="off"
		autocapitalize="none"
		spellcheck="false"
		placeholder={q.placeholder}
		aria-describedby="quick-line-help {quick ? 'quick-line-preview' : ''}"
		aria-invalid={refused && quick && quick.problems.length > 0 ? 'true' : undefined}
		bind:value={text}
		oninput={() => (refused = false)}
		{onkeydown}
	/>
	<p id="quick-line-help" class="text-xs text-muted-foreground">{q.help}</p>

	{#if quick}
		<div id="quick-line-preview" class="rounded-lg border bg-muted/40 p-3 text-sm">
			<p class="mb-2 text-xs font-medium text-muted-foreground">{q.preview}</p>
			{#if quick.problems.length > 0}
				<!-- A list stays a list: the role that reads it out is on the frame around it. -->
				<div class="mb-2 text-destructive" role={refused ? 'alert' : undefined}>
					<ul class="list-inside list-disc">
						{#each quick.problems as problem (problem.part + problem.code)}
							<li>{problemText(problem)}</li>
						{/each}
					</ul>
				</div>
			{/if}
			<p>
				<span class="font-mono">{quick.date ?? q.keepsDate}</span>
				<span class="mx-1">·</span>
				{quick.text || q.noText}
			</p>
			{#if quick.lines.length > 0}
				<table class="mt-2 w-full max-w-2xl">
					<caption class="sr-only">{q.preview}</caption>
					<thead class="text-left text-xs text-muted-foreground">
						<tr>
							<th scope="col" class="w-20 font-medium">{t.vouchers.account}</th>
							<th scope="col" class="font-medium">{t.vouchers.accountName}</th>
							<th scope="col" class="amount w-32 font-medium">{t.common.debit}</th>
							<th scope="col" class="amount w-32 font-medium">{t.common.credit}</th>
						</tr>
					</thead>
					<tbody>
						{#each quick.lines as line, index (index)}
							{@const account = context.accounts.get(line.account)}
							<tr>
								<td class="font-mono">{account?.number}</td>
								<td>
									{account?.name}
									{#if line.foreign !== null}
										<span class="text-xs text-muted-foreground">
											({show(line.foreign)}
											{account?.currency})
										</span>
									{/if}
								</td>
								<td class="amount">{line.amount > zero ? show(line.amount) : ''}</td>
								<td class="amount">{line.amount < zero ? show(-line.amount) : ''}</td>
							</tr>
						{/each}
					</tbody>
				</table>
			{/if}
		</div>
	{/if}
</div>
