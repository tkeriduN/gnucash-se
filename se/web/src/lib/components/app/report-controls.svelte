<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What every report is asked with: the period, whether vouchers that are not
posted are counted, and a button to print it. The answers are kept in the
address of the page (src/lib/reports/period.ts); a view puts its own
fields beside these through the snippet.
-->
<script lang="ts">
	import PrinterIcon from '@lucide/svelte/icons/printer';
	import type { Snippet } from 'svelte';
	import { goto } from '$app/navigation';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		monthBefore,
		monthOf,
		writeQuery,
		type Period,
		type ReportQuery
	} from '#lib/reports/period.js';
	import NativeSelect from './native-select.svelte';

	let {
		companyId,
		query,
		fallback,
		more = {},
		children,
		options
	}: {
		companyId: string;
		/** What the address says now. */
		query: ReportQuery;
		/** The fiscal year of today: the period when the address says none. */
		fallback: Period;
		/** What else the view keeps in the address, to carry along. */
		more?: Record<string, string>;
		/** The view's own fields, before the period. */
		children?: Snippet;
		/** The view's own switches, beside the one for vouchers not posted. */
		options?: Snippet;
	} = $props();

	const r = $derived(i18n.t.reports);

	/* The fields hold what is typed until it is a date. */
	let from = $state('');
	let to = $state('');
	$effect(() => {
		from = query.from;
		to = query.to;
	});

	let years = $state<Schemas['FiscalYear'][]>([]);
	$effect(() => {
		void unwrap(
			api.GET('/companies/{company}/fiscal-years', { params: { path: { company: companyId } } })
		)
			.then((list) => (years = list.items))
			.catch(() => (years = []));
	});

	/* The periods to choose among: the fiscal years, latest first, and the
	 * months around today. */
	const choices = $derived.by(() => {
		const listed: { id: string; label: string; period: Period }[] = [];
		const known = years.map((year) => ({ from: year.start, to: year.end }));
		if (!known.some((year) => year.from === fallback.from)) known.push(fallback);
		known.sort((a, b) => b.from.localeCompare(a.from));
		for (const year of known)
			listed.push({
				id: `year-${year.from}`,
				label: r.fiscalYear(year.from, year.to),
				period: year
			});
		listed.push({ id: 'this-month', label: r.thisMonth, period: monthOf(today()) });
		listed.push({ id: 'last-month', label: r.lastMonth, period: monthBefore(today()) });
		return listed;
	});
	const chosen = $derived(
		choices.find((choice) => choice.period.from === query.from && choice.period.to === query.to)
			?.id ?? 'custom'
	);

	function go(next: ReportQuery) {
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(page.url.pathname + writeQuery(next, more), {
			replace: true,
			reset: false
		});
	}

	function settle() {
		const first = parseDateInput(from, query.from) ?? from;
		const last = parseDateInput(to, query.to) ?? to;
		from = first;
		to = last;
		if (/^\d{4}-\d{2}-\d{2}$/.test(first) && /^\d{4}-\d{2}-\d{2}$/.test(last) && first <= last)
			go({ ...query, from: first, to: last });
	}

	const invalid = $derived(
		from !== query.from || to !== query.to
			? !(/^\d{4}-\d{2}-\d{2}$/.test(from) && /^\d{4}-\d{2}-\d{2}$/.test(to) && from <= to)
			: false
	);
</script>

<search class="flex flex-wrap items-end gap-4 print:hidden" aria-label={r.controls}>
	{@render children?.()}
	<div class="flex flex-col gap-1.5">
		<Label for="report-period">{r.period}</Label>
		<NativeSelect
			id="report-period"
			class="w-64"
			value={chosen}
			onchange={(event: Event & { currentTarget: HTMLSelectElement }) => {
				const choice = choices.find((one) => one.id === event.currentTarget.value);
				if (choice) go({ ...query, ...choice.period });
			}}
		>
			{#each choices as choice (choice.id)}
				<option value={choice.id}>{choice.label}</option>
			{/each}
			<option value="custom" disabled={chosen !== 'custom'}>{r.customPeriod}</option>
		</NativeSelect>
	</div>
	<div class="flex flex-col gap-1.5">
		<Label for="report-from">{r.from}</Label>
		<Input
			id="report-from"
			class="w-32 font-mono"
			autocomplete="off"
			spellcheck="false"
			aria-invalid={invalid ? 'true' : undefined}
			aria-describedby={invalid ? 'report-period-error' : undefined}
			bind:value={from}
			onchange={settle}
		/>
	</div>
	<div class="flex flex-col gap-1.5">
		<Label for="report-to">{r.to}</Label>
		<Input
			id="report-to"
			class="w-32 font-mono"
			autocomplete="off"
			spellcheck="false"
			aria-invalid={invalid ? 'true' : undefined}
			aria-describedby={invalid ? 'report-period-error' : undefined}
			bind:value={to}
			onchange={settle}
		/>
	</div>
	<label class="flex h-8 items-center gap-2 text-sm">
		<input
			type="checkbox"
			class="size-4"
			checked={query.drafts}
			onchange={(event) => go({ ...query, drafts: event.currentTarget.checked })}
		/>
		{r.includeDrafts}
	</label>
	{@render options?.()}
	<Button type="button" variant="outline" class="ml-auto" onclick={() => window.print()}>
		<PrinterIcon aria-hidden="true" />
		{r.print}
	</Button>
	{#if invalid}
		<p id="report-period-error" class="w-full text-xs text-destructive" role="alert">
			{r.periodInvalid}
		</p>
	{/if}
</search>

<!-- On paper: what the report is of, in place of the fields. -->
<p class="hidden text-sm print:block">
	{r.printedPeriod(query.from, query.to)}
	{query.drafts ? r.printedWithDrafts : r.printedPostedOnly}
</p>
