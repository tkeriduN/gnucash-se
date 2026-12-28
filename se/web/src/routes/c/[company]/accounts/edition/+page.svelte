<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The chart of accounts is changed to another edition (design 19). A chart
and the first day of a fiscal year are chosen, and the server says what the
change would do, group by group. What can be chosen is chosen here: which
accounts take their new names, what takes the place of an account that is
gone, and whether unused accounts of the company's own are hidden. The
change is made as it was looked at, or not at all.
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteMap, SvelteSet } from 'svelte/reactivity';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import {
		candidates,
		firstDays,
		goneUnused,
		goneUsed,
		hasBalance,
		hindrances,
		isEmpty,
		numberedNames,
		otherNames,
		ownUnused,
		plainName,
		request,
		type ChartEditionDone,
		type ChartEditionPlan
	} from '#lib/chart-edition/plan.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const c = $derived(t.chartEdition);
	const path = $derived({ params: { path: { company: params.company } } });
	const to = $derived({ company: params.company });
	const mayChange = $derived(company.can('chart.change'));

	/* --- What there is to choose between ------------------------------ */

	let templates = $state<Schemas['ChartTemplate'][]>([]);
	let accounts = $state<Schemas['Account'][]>([]);
	let years = $state<Schemas['FiscalYear'][]>([]);
	let ready = $state(false);
	let failure = $state('');

	/** The chart that the company has now: that of its last change, or the
	 *  one it began with. */
	const chartNow = $derived(
		company.info?.chart_editions?.at(-1)?.chart_template ?? company.info?.chart_template ?? ''
	);
	const titleNow = $derived(templates.find((one) => one.id === chartNow)?.title ?? '');
	const offered = $derived(templates.filter((one) => one.begin_with));
	const days = $derived(firstDays(today(), company.info?.fiscal_year_start ?? '01-01', years));

	let template = $state('');
	let day = $state('');

	async function prepare() {
		try {
			const [charts, chart, laid] = await Promise.all([
				unwrap(api.GET('/chart-templates')),
				unwrap(api.GET('/companies/{company}/accounts', path)),
				unwrap(api.GET('/companies/{company}/fiscal-years', path))
			]);
			templates = charts.items;
			accounts = chart.items;
			years = laid.items;
			template = (offered.find((one) => one.id !== chartNow) ?? offered[0])?.id ?? '';
			day = days.next;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		ready = true;
	}

	$effect(() => {
		void params.company;
		untrack(() => {
			if (mayChange) void prepare();
		});
	});

	/* --- The plan ------------------------------------------------------- */

	let plan = $state<ChartEditionPlan | null>(null);
	let reading = $state(false);
	/** One key for a plan: asking again after a lost answer changes the
	 *  chart once. */
	let key = '';
	let planHeading = $state<HTMLElement | null>(null);

	const names = new SvelteSet<string>();
	let numbered = $state(false);
	const replacements = new SvelteMap<string, string>();
	let hideOwnUnused = $state(false);
	let addedOpen = $state(false);
	let unusedOpen = $state(false);
	let ownOpen = $state(false);

	const titleOf = (id: string) => templates.find((one) => one.id === id)?.title ?? id;
	const other = $derived(plan ? otherNames(plan) : []);
	const withNumber = $derived(plan ? numberedNames(plan) : []);
	const everyName = $derived(other.length > 0 && names.size === other.length);
	const used = $derived(plan ? goneUsed(plan) : []);
	const unused = $derived(plan ? goneUnused(plan) : []);
	const ownToHide = $derived(plan ? ownUnused(plan) : []);
	const allowed = $derived(plan ? candidates(plan, accounts) : []);
	const nameOf = $derived(new Map(allowed.map((one) => [one.key, one.name])));
	const stopped = $derived(plan ? hindrances(plan, replacements, allowed) : []);
	const whyStopped = $derived(new Map(stopped.map((one) => [one.key, one.why])));
	const retyped = $derived(plan ? plan.types.filter((one) => one.changed) : []);
	const typeKept = $derived(plan ? plan.types.filter((one) => !one.changed) : []);

	/** An account as it is said: its number and its name, once each. */
	const numberOf = (one: { key: string; name: string }) => (one.key === one.name ? '' : one.key);
	const label = (one: { key: string; name: string }) =>
		`${numberOf(one)} ${plainName(one.key, one.name)}`.trim();

	/** Read the plan. @a keep: what was chosen stays where the new plan
	 *  still has it, as after somebody else changed something meanwhile. */
	async function read(keep: boolean) {
		if (!template || !day || reading) return;
		reading = true;
		try {
			const made = await unwrap(
				api.GET('/companies/{company}/chart-edition', {
					params: { path: { company: params.company }, query: { template, from: day } }
				})
			);
			const before = { names: new Set(names), replacements: new Map(replacements) };
			const first = !keep || !plan;
			plan = made;
			key = idempotencyKey();
			names.clear();
			for (const one of otherNames(made))
				if (first || before.names.has(one.key)) names.add(one.key);
			if (first) numbered = numberedNames(made).length > 0;
			replacements.clear();
			if (!first)
				for (const one of goneUsed(made)) {
					const by = before.replacements.get(one.key);
					if (by) replacements.set(one.key, by);
				}
			if (first) hideOwnUnused = false;
			addedOpen = unusedOpen = ownOpen = false;
			failure = '';
			if (first) {
				await tick();
				planHeading?.focus();
			}
		} catch (error) {
			plan = null;
			failure = describeFailure(error).message;
		} finally {
			reading = false;
		}
	}

	function show(event: SubmitEvent) {
		event.preventDefault();
		void read(false);
	}

	function chooseName(account: string, on: boolean) {
		if (on) names.add(account);
		else names.delete(account);
	}

	/* --- The change ------------------------------------------------------ */

	let confirming = $state(false);
	let changing = $state(false);
	let changeFailure = $state('');
	let done = $state<ChartEditionDone | null>(null);

	async function change() {
		if (!plan || changing || stopped.length > 0) return;
		changing = true;
		changeFailure = '';
		try {
			done = await unwrap(
				api.POST('/companies/{company}/chart-edition', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': key }
					},
					body: request(plan, { names, numbered, replacements, hideOwnUnused })
				})
			);
			confirming = false;
			plan = null;
			// The company says its editions; the menu and the reports go by them.
			await company.open(params.company);
			await tick();
			document.getElementById('chart-edition-done')?.focus();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				confirming = false;
				toast.error(c.changed);
				await read(true);
			} else changeFailure = problem.message;
		} finally {
			changing = false;
		}
	}

	const amount = (text: string) => formatApi(text, { language: i18n.language });
	const counts = $derived(
		done
			? [
					[c.done.added, done.added] as const,
					[c.done.renamed, done.renamed] as const,
					[c.done.moved, done.moved] as const,
					[c.done.retyped, done.retyped] as const,
					[c.done.hidden, done.hidden] as const,
					[c.done.left, done.left] as const,
					[c.done.back, done.back] as const
				].filter(([, count]) => count > 0)
			: []
	);
</script>

<svelte:head><title>{c.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<p>
		<a
			class="text-sm text-primary underline underline-offset-4"
			href={resolve('/c/[company]/accounts', to)}
		>
			{c.backToAccounts}
		</a>
	</p>
	<h1 class="text-xl font-semibold">{c.title}</h1>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !mayChange}
		<Alert.Root role="note">
			<Alert.Description>{c.noRight}</Alert.Description>
		</Alert.Root>
	{:else if done}
		<section class="flex flex-col gap-3" aria-labelledby="chart-edition-done">
			<h2 id="chart-edition-done" tabindex="-1" class="text-lg font-semibold outline-none">
				{c.done.title}
			</h2>
			<p class="text-sm">{c.done.summary(titleOf(done.template), done.from)}</p>
			{#if counts.length > 0}
				<ul class="list-disc pl-6 text-sm">
					{#each counts as [text, count], index (index)}
						<li>{text(count)}</li>
					{/each}
				</ul>
			{/if}
			{#if done.voucher}
				<p class="text-sm">
					{c.done.voucher}
					<a
						class="font-medium text-primary underline underline-offset-4"
						href={resolve('/c/[company]/vouchers/[voucher]', {
							company: params.company,
							voucher: done.voucher
						})}
					>
						{c.done.toVoucher}
					</a>
				</p>
			{/if}
			<p class="text-sm text-muted-foreground">{c.done.next}</p>
			<div class="flex flex-wrap gap-2">
				<Button href={resolve('/c/[company]/accounts', to)}>{c.done.toAccounts}</Button>
				<Button variant="outline" href={resolve('/c/[company]/accounts/vat-boxes', to)}>
					{t.accounts.reviewVatBoxes}
				</Button>
				<Button variant="outline" href={resolve('/c/[company]/accounts/sru-codes', to)}>
					{t.accounts.reviewSruCodes}
				</Button>
			</div>
		</section>
	{:else if !ready}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<p class="text-sm text-muted-foreground">{c.intro}</p>

		<form class="flex flex-col gap-4 rounded-lg border p-4" onsubmit={show}>
			<fieldset class="flex flex-col gap-3">
				<legend class="mb-2 text-sm font-medium">{c.template}</legend>
				{#if titleNow}
					<p class="text-sm text-muted-foreground">{c.current(titleNow)}</p>
				{/if}
				{#each offered as one (one.id)}
					<div class="flex items-start gap-2">
						<input
							type="radio"
							id="edition-{one.id}"
							name="template"
							class="mt-1 size-4"
							value={one.id}
							aria-describedby={one.description ? `edition-${one.id}-help` : undefined}
							bind:group={template}
							onchange={() => (plan = null)}
						/>
						<div class="flex flex-col">
							<label for="edition-{one.id}" class="text-sm font-medium">{one.title}</label>
							{#if one.description}
								<p id="edition-{one.id}-help" class="text-xs text-muted-foreground">
									{one.description}
								</p>
							{/if}
						</div>
					</div>
				{/each}
			</fieldset>

			<fieldset class="flex flex-col gap-2" aria-describedby="edition-day-help">
				<legend class="mb-2 text-sm font-medium">{c.day}</legend>
				<label class="flex items-center gap-2 text-sm">
					<input
						type="radio"
						name="day"
						class="size-4"
						value={days.next}
						bind:group={day}
						onchange={() => (plan = null)}
					/>
					{c.dayNext(days.next)}
				</label>
				{#if days.current}
					<label class="flex items-center gap-2 text-sm">
						<input
							type="radio"
							name="day"
							class="size-4"
							value={days.current}
							bind:group={day}
							onchange={() => (plan = null)}
						/>
						{c.dayCurrent(days.current)}
					</label>
				{/if}
				<p id="edition-day-help" class="text-xs text-muted-foreground">{c.dayHelp}</p>
			</fieldset>

			<div class="flex items-center gap-3">
				<Button
					type="submit"
					variant={plan ? 'outline' : 'default'}
					disabled={reading || !template}
				>
					{c.show}
				</Button>
				<p class="text-sm text-muted-foreground" role="status">{reading ? c.reading : ''}</p>
			</div>
		</form>

		{#if plan}
			<h2
				class="text-lg font-semibold outline-none"
				tabindex="-1"
				bind:this={planHeading}
				data-testid="plan-heading"
			>
				{c.planTitle(titleOf(plan.template), plan.from)}
			</h2>

			{#if isEmpty(plan)}
				<p class="text-sm" role="status">{c.nothing}</p>
			{:else}
				{#if !plan.from_known}
					<Alert.Root role="note">
						<Alert.Description>{c.fromUnknown}</Alert.Description>
					</Alert.Root>
				{/if}
				{#if plan.report_layout}
					<p class="text-sm">{c.layout}</p>
				{/if}

				{#if plan.added.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-added">
						<h3 id="edition-added" class="font-semibold">{c.added.title}</h3>
						<p class="text-sm">{c.added.count(plan.added.length)}</p>
						<details
							class="text-sm"
							ontoggle={(event) => (addedOpen = event.currentTarget.open)}
							data-group="added"
						>
							<summary class="cursor-pointer text-primary underline underline-offset-4">
								{c.showAccounts(plan.added.length)}
							</summary>
							{#if addedOpen}
								<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
								<div
									class="mt-2 max-h-96 overflow-auto rounded-lg border"
									role="region"
									aria-label={c.added.caption}
									tabindex="0"
								>
									<table class="w-full text-sm">
										<caption class="sr-only">{c.added.caption}</caption>
										<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
											<tr class="border-b">
												<th scope="col" class="px-3 py-2 font-medium">{c.account}</th>
												<th scope="col" class="w-40 px-3 py-2 font-medium">{t.accounts.type}</th>
											</tr>
										</thead>
										<tbody>
											{#each plan.added as one (one.key)}
												<tr class="border-b last:border-b-0">
													<th
														scope="row"
														class="px-3 py-1 text-left font-normal {one.heading
															? 'font-semibold'
															: ''}"
													>
														<span class="font-mono">{one.number ?? ''}</span>
														{one.name}
													</th>
													<td class="px-3 py-1">
														{one.heading ? t.accounts.headingBadge : t.accounts.types[one.type]}
													</td>
												</tr>
											{/each}
										</tbody>
									</table>
								</div>
							{/if}
						</details>
					</section>
				{/if}

				{#if other.length > 0 || withNumber.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-names">
						<h3 id="edition-names" class="font-semibold">{c.names.title}</h3>
						{#if other.length > 0}
							<p class="text-sm text-muted-foreground">{c.names.intro}</p>
							<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
							<div
								class="max-h-[28rem] overflow-auto rounded-lg border"
								role="region"
								aria-labelledby="edition-names-caption"
								tabindex="0"
							>
								<table class="w-full min-w-[34rem] text-sm">
									<caption id="edition-names-caption" class="sr-only">{c.names.caption}</caption>
									<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
										<tr class="border-b">
											<th scope="col" class="w-10 px-3 py-2">
												<span class="sr-only">{c.names.choose}</span>
												<input
													type="checkbox"
													class="size-4 align-middle"
													aria-label={c.names.chooseAll}
													checked={everyName}
													indeterminate={names.size > 0 && !everyName}
													onchange={(event) => {
														const on = event.currentTarget.checked;
														for (const one of other) chooseName(one.key, on);
													}}
												/>
											</th>
											<th scope="col" class="w-20 px-3 py-2 font-medium">{c.account}</th>
											<th scope="col" class="px-3 py-2 font-medium">{c.names.oldName}</th>
											<th scope="col" class="px-3 py-2 font-medium">{c.names.newName}</th>
										</tr>
									</thead>
									<tbody>
										{#each other as one (one.key)}
											<tr class="border-b last:border-b-0" data-account={one.key}>
												<td class="px-3 py-1.5 align-top">
													<input
														type="checkbox"
														class="size-4 align-middle"
														aria-label={c.names.chooseOne(one.key)}
														checked={names.has(one.key)}
														onchange={(event) => chooseName(one.key, event.currentTarget.checked)}
													/>
												</td>
												<th
													scope="row"
													class="px-3 py-1.5 text-left align-top font-mono font-normal"
												>
													{one.number ?? one.key}
												</th>
												<td class="px-3 py-1.5 align-top">{one.old_name}</td>
												<td class="px-3 py-1.5 align-top">{one.new_name}</td>
											</tr>
										{/each}
									</tbody>
								</table>
							</div>
							<p class="text-sm text-muted-foreground" role="status">
								{c.names.chosen(names.size, other.length)}
							</p>
						{/if}
						{#if withNumber.length > 0}
							<label class="flex items-start gap-2 text-sm">
								<input
									type="checkbox"
									class="mt-0.5 size-4"
									aria-describedby="edition-numbered-help"
									bind:checked={numbered}
								/>
								{c.names.numbered(withNumber.length)}
							</label>
							<p id="edition-numbered-help" class="text-xs text-muted-foreground">
								{c.names.numberedHelp}
							</p>
						{/if}
					</section>
				{/if}

				{#if plan.places.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-places">
						<h3 id="edition-places" class="font-semibold">{c.places.title}</h3>
						<p class="text-sm">{c.places.count(plan.places.length)}</p>
					</section>
				{/if}

				{#if plan.types.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-types">
						<h3 id="edition-types" class="font-semibold">{c.types.title}</h3>
						{#if retyped.length > 0}
							<p class="text-sm">{c.types.changed(retyped.length)}</p>
						{/if}
						{#if typeKept.length > 0}
							<p class="text-sm">{c.types.kept}</p>
						{/if}
						<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
						<div
							class="max-h-80 overflow-auto rounded-lg border"
							role="region"
							aria-labelledby="edition-types-caption"
							tabindex="0"
						>
							<table class="w-full min-w-[30rem] text-sm">
								<caption id="edition-types-caption" class="sr-only">{c.types.caption}</caption>
								<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
									<tr class="border-b">
										<th scope="col" class="px-3 py-2 font-medium">{c.account}</th>
										<th scope="col" class="px-3 py-2 font-medium">{c.types.oldType}</th>
										<th scope="col" class="px-3 py-2 font-medium">{c.types.newType}</th>
										<th scope="col" class="px-3 py-2 font-medium">
											<span class="sr-only">{c.types.changes}</span>
										</th>
									</tr>
								</thead>
								<tbody>
									{#each plan.types as one (one.key)}
										<tr class="border-b last:border-b-0" data-account={one.key}>
											<th scope="row" class="px-3 py-1.5 text-left font-mono font-normal">
												{one.key}
											</th>
											<td class="px-3 py-1.5">{t.accounts.types[one.old_type]}</td>
											<td class="px-3 py-1.5">{t.accounts.types[one.new_type]}</td>
											<td class="px-3 py-1.5">{one.changed ? c.types.changes : c.types.stays}</td>
										</tr>
									{/each}
								</tbody>
							</table>
						</div>
					</section>
				{/if}

				{#if used.length > 0 || unused.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-gone">
						<h3 id="edition-gone" class="font-semibold">{c.gone.title}</h3>
						{#if used.length > 0}
							<p class="text-sm text-muted-foreground">{c.gone.usedIntro}</p>
							{#if !plan.balances_movable}
								<Alert.Root role="note">
									<Alert.Description>{c.gone.notMovable}</Alert.Description>
								</Alert.Root>
							{/if}
							<datalist id="edition-candidates">
								{#each allowed as one (one.key)}
									<option value={one.key}>{one.name}</option>
								{/each}
							</datalist>
							<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
							<div
								class="overflow-x-auto rounded-lg border"
								role="region"
								aria-labelledby="edition-gone-caption"
								tabindex="0"
							>
								<table class="w-full min-w-[40rem] text-sm">
									<caption id="edition-gone-caption" class="sr-only">{c.gone.caption}</caption>
									<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
										<tr class="border-b">
											<th scope="col" class="px-3 py-2 font-medium">{c.account}</th>
											<th scope="col" class="w-36 px-3 py-2 text-right font-medium">
												{c.gone.balance}
											</th>
											<th scope="col" class="w-80 px-3 py-2 font-medium">{c.gone.replacement}</th>
										</tr>
									</thead>
									<tbody>
										{#each used as one (one.key)}
											{@const by = replacements.get(one.key)?.trim() ?? ''}
											{@const why = whyStopped.get(one.key)}
											<tr class="border-b last:border-b-0" data-account={one.key}>
												<th scope="row" class="px-3 py-2 text-left align-top font-normal">
													<span class="font-mono">{numberOf(one)}</span>
													{plainName(one.key, one.name)}
												</th>
												<td class="amount px-3 py-2 text-right align-top">
													{#if hasBalance(one) && one.balance !== undefined}
														{amount(one.balance)}
														<span class="text-xs text-muted-foreground">{plan.currency}</span>
													{/if}
												</td>
												<td class="px-3 py-2 align-top">
													<div class="flex flex-col gap-1">
														<Input
															class="h-8 w-40 font-mono"
															list="edition-candidates"
															inputmode="numeric"
															autocomplete="off"
															placeholder={c.gone.replacementPlaceholder}
															aria-label={c.gone.replacementFor(label(one))}
															aria-invalid={why ? 'true' : undefined}
															aria-describedby={why ? `edition-why-${one.key}` : undefined}
															value={replacements.get(one.key) ?? ''}
															oninput={(event: { currentTarget: HTMLInputElement }) =>
																replacements.set(one.key, event.currentTarget.value)}
														/>
														{#if why}
															<p id="edition-why-{one.key}" class="text-xs text-destructive">
																{c.gone.hindrances[why]}
															</p>
														{:else if by && nameOf.has(by)}
															<p class="text-xs text-muted-foreground">{by} {nameOf.get(by)}</p>
														{/if}
														{#if one.suggested && by !== one.suggested.by}
															{@const suggestion = one.suggested}
															{@const because =
																c.gone.because[suggestion.because as keyof typeof c.gone.because]}
															<p class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
																<span>
																	{c.gone.suggested(
																		`${suggestion.by} ${nameOf.get(suggestion.by) ?? ''}`.trim()
																	)}
																</span>
																{#if suggestion.look}
																	<Badge variant="secondary">{c.gone.look}</Badge>
																{/if}
																<Button
																	type="button"
																	variant="outline"
																	size="sm"
																	class="h-6 px-2 text-xs"
																	aria-label={c.gone.useFor(label(one))}
																	onclick={() => replacements.set(one.key, suggestion.by)}
																>
																	{c.gone.use}
																</Button>
															</p>
															{#if because}
																<p class="text-xs text-muted-foreground">{because}</p>
															{/if}
														{/if}
													</div>
												</td>
											</tr>
										{/each}
									</tbody>
								</table>
							</div>
						{/if}
						{#if unused.length > 0}
							<p class="text-sm">{c.gone.unused(unused.length)}</p>
							<details
								class="text-sm"
								ontoggle={(event) => (unusedOpen = event.currentTarget.open)}
								data-group="unused"
							>
								<summary class="cursor-pointer text-primary underline underline-offset-4">
									{c.showAccounts(unused.length)}
								</summary>
								{#if unusedOpen}
									<ul class="mt-2 columns-1 gap-6 sm:columns-2" aria-label={c.gone.unusedCaption}>
										{#each unused as one (one.key)}
											<li>
												<span class="font-mono">{numberOf(one)}</span>
												{plainName(one.key, one.name)}
											</li>
										{/each}
									</ul>
								{/if}
							</details>
						{/if}
					</section>
				{/if}

				{#if plan.back.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-back">
						<h3 id="edition-back" class="font-semibold">{c.back.title}</h3>
						<p class="text-sm">{c.back.intro}</p>
						<ul class="columns-1 gap-6 text-sm sm:columns-2" aria-labelledby="edition-back">
							{#each plan.back as one (one.key)}
								<li>
									<span class="font-mono">{numberOf(one)}</span>
									{plainName(one.key, one.name)}
								</li>
							{/each}
						</ul>
					</section>
				{/if}

				{#if plan.own.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-own">
						<h3 id="edition-own" class="font-semibold">{c.own.title}</h3>
						<p class="text-sm">{c.own.intro(plan.own.length)}</p>
						<details
							class="text-sm"
							ontoggle={(event) => (ownOpen = event.currentTarget.open)}
							data-group="own"
						>
							<summary class="cursor-pointer text-primary underline underline-offset-4">
								{c.showAccounts(plan.own.length)}
							</summary>
							{#if ownOpen}
								<ul class="mt-2 columns-1 gap-6 sm:columns-2" aria-label={c.own.caption}>
									{#each plan.own as one (one.key)}
										<li>
											<span class="font-mono">{numberOf(one)}</span>
											{plainName(one.key, one.name)}
										</li>
									{/each}
								</ul>
							{/if}
						</details>
						{#if ownToHide.length > 0}
							<label class="flex items-start gap-2 text-sm">
								<input type="checkbox" class="mt-0.5 size-4" bind:checked={hideOwnUnused} />
								{c.own.hide(ownToHide.length)}
							</label>
						{/if}
					</section>
				{/if}

				{#if plan.look.length > 0}
					<section class="flex flex-col gap-2" aria-labelledby="edition-look">
						<h3 id="edition-look" class="font-semibold">{c.look.title}</h3>
						<p class="text-sm text-muted-foreground">{c.look.intro}</p>
						<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
						<div
							class="overflow-x-auto rounded-lg border"
							role="region"
							aria-labelledby="edition-look-caption"
							tabindex="0"
						>
							<table class="w-full min-w-[28rem] text-sm">
								<caption id="edition-look-caption" class="sr-only">{c.look.caption}</caption>
								<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
									<tr class="border-b">
										<th scope="col" class="px-3 py-2 font-medium">{c.look.what}</th>
										<th scope="col" class="w-32 px-3 py-2 font-medium">{c.account}</th>
									</tr>
								</thead>
								<tbody>
									{#each plan.look as one, index (index)}
										<tr class="border-b last:border-b-0">
											<th scope="row" class="px-3 py-1.5 text-left font-normal">
												{c.look.kinds[one.kind]}: {one.name ?? one.id}
											</th>
											<td class="px-3 py-1.5 font-mono">{one.account}</td>
										</tr>
									{/each}
								</tbody>
							</table>
						</div>
					</section>
				{/if}

				<div class="flex flex-wrap items-center gap-3 border-t pt-4">
					<Button
						type="button"
						disabled={changing || stopped.length > 0}
						onclick={() => {
							changeFailure = '';
							confirming = true;
						}}
					>
						{c.change}
					</Button>
					<p class="text-sm text-destructive" role="status">
						{stopped.length > 0 ? c.fixFirst : ''}
					</p>
				</div>
			{/if}
		{/if}
	{/if}
</div>

<Dialog.Root bind:open={confirming}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{c.confirmTitle}</Dialog.Title>
			<Dialog.Description>
				{plan ? c.confirmBody(titleOf(plan.template), plan.from) : ''}
			</Dialog.Description>
		</Dialog.Header>
		{#if changeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{changeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<p class="text-sm text-muted-foreground" role="status">{changing ? c.changing : ''}</p>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (confirming = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" disabled={changing} onclick={change}>{c.change}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
