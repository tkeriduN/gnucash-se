<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Posting ("bokföra"): everything up to a date is given its numbers and can
no longer be changed. What that would do is shown first, and it is done
with the plan that was shown; it cannot be undone.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { isDate, parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { monthBefore } from '#lib/reports/period.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const p = $derived(t.posting);
	const path = $derived({ params: { path: { company: params.company } } });
	const mayLock = $derived(company.can('posting.lock'));

	let status = $state<Schemas['LockStatus'] | null>(null);
	let failure = $state('');
	let date = $state('');
	let dateProblem = $state('');
	let plan = $state<Schemas['LockPlan'] | null>(null);
	let planFailure = $state('');
	let planning = $state(false);
	let confirmOpen = $state(false);
	let posting = $state(false);

	async function readStatus() {
		try {
			status = await unwrap(api.GET('/companies/{company}/lock', path));
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* Once, and the date to start from: the end of last month, if that is
	 * not posted already. */
	let started = false;
	$effect(() => {
		if (!company.info || started) return;
		started = true;
		const suggested = monthBefore(today()).to;
		date = !company.info.lock_date || suggested > company.info.lock_date ? suggested : '';
		void readStatus();
	});

	async function showPlan(event?: SubmitEvent) {
		event?.preventDefault();
		const settled = parseDateInput(date, today()) ?? date;
		date = settled;
		plan = null;
		planFailure = '';
		dateProblem = '';
		if (!isDate(settled)) {
			dateProblem = p.dateInvalid;
			await tick();
			document.getElementById('posting-date')?.focus();
			return;
		}
		planning = true;
		try {
			plan = await unwrap(
				api.GET('/companies/{company}/lock/plan', {
					params: { path: { company: params.company }, query: { date: settled } }
				})
			);
			await tick();
			document.getElementById('posting-plan')?.focus();
		} catch (error) {
			planFailure = describeFailure(error).message;
		} finally {
			planning = false;
		}
	}

	async function post() {
		if (!plan || posting) return;
		posting = true;
		try {
			const outcome = await unwrap(
				api.POST('/companies/{company}/lock', {
					...path,
					body: { date: plan.date, plan_etag: plan.etag }
				})
			);
			confirmOpen = false;
			toast.success(p.posted(outcome.posted, outcome.date));
			plan = null;
			date = '';
			// The lock has moved: the rest of the client is told.
			await Promise.all([company.open(params.company), readStatus()]);
		} catch (error) {
			const problem = describeFailure(error);
			confirmOpen = false;
			if (problem.conflict) {
				// Something was entered or changed since the plan was shown.
				toast.error(p.planChanged);
				await showPlan();
			} else planFailure = problem.message;
		} finally {
			posting = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['lock', 'vouchers'],
		() => readStatus()
	);
</script>

<svelte:head><title>{p.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-3xl flex-col gap-6">
	<h1 class="text-xl font-semibold">{p.title}</h1>
	<p class="text-sm text-muted-foreground">{p.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if status}
		<section class="flex flex-col gap-2" aria-labelledby="posting-status">
			<h2 id="posting-status" class="text-base font-semibold">{p.statusTitle}</h2>
			<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
				<dt class="text-muted-foreground">{t.company.postedThrough}</dt>
				<dd class="font-mono">{status.lock_date ?? t.company.nothingPosted}</dd>
				<dt class="text-muted-foreground">{p.overdue}</dt>
				<dd>
					{#if status.overdue.cash + status.overdue.other === 0}
						{p.nothingOverdue}
					{:else}
						{p.overdueCount(status.overdue.cash, status.overdue.other)}
						{#if status.overdue.oldest}{p.overdueOldest(status.overdue.oldest)}{/if}
					{/if}
				</dd>
			</dl>
			{#if status.overdue.cash + status.overdue.other > 0}
				<p class="text-sm text-muted-foreground">{p.overdueHelp}</p>
			{/if}
		</section>
	{:else if !failure}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{/if}

	{#if mayLock && status}
		<section class="flex flex-col gap-3" aria-labelledby="posting-do">
			<h2 id="posting-do" class="text-base font-semibold">{p.doTitle}</h2>
			<form class="flex flex-wrap items-start gap-3" novalidate onsubmit={showPlan}>
				<div class="flex flex-col gap-1.5">
					<Label for="posting-date">{p.through} *</Label>
					<Input
						id="posting-date"
						name="date"
						class="w-36 font-mono"
						required
						autocomplete="off"
						spellcheck="false"
						aria-invalid={dateProblem ? 'true' : undefined}
						aria-describedby={dateProblem ? 'posting-date-error' : 'posting-date-help'}
						bind:value={date}
						oninput={() => {
							dateProblem = '';
							plan = null;
						}}
					/>
					{#if dateProblem}
						<p id="posting-date-error" class="text-xs text-destructive">{dateProblem}</p>
					{:else}
						<p id="posting-date-help" class="text-xs text-muted-foreground">
							{t.vouchers.dateHelp}
						</p>
					{/if}
				</div>
				<Button type="submit" variant="outline" class="mt-[1.375rem]" disabled={planning}>
					{p.showPlan}
				</Button>
			</form>

			{#if planFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Title>{p.refusedTitle}</Alert.Title>
					<Alert.Description>{planFailure}</Alert.Description>
				</Alert.Root>
			{/if}

			{#if plan}
				<div id="posting-plan" tabindex="-1" class="flex flex-col gap-3 outline-none">
					<p class="text-sm" role="status">
						{plan.total === 0 ? p.planEmpty(plan.date) : p.planTotal(plan.total, plan.date)}
					</p>
					{#if plan.groups.length > 0}
						<div class="overflow-x-auto rounded-lg border">
							<table class="w-full text-sm">
								<caption class="sr-only">{p.planCaption(plan.date)}</caption>
								<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
									<tr class="border-b">
										<th scope="col" class="px-3 py-2 font-medium">{t.vouchers.series}</th>
										<th scope="col" class="px-3 py-2 font-medium">{p.period}</th>
										<th scope="col" class="amount px-3 py-2 font-medium">{p.count}</th>
										<th scope="col" class="px-3 py-2 font-medium">{p.numbers}</th>
									</tr>
								</thead>
								<tbody>
									{#each plan.groups as group (group.series + group.period)}
										<tr class="border-b last:border-b-0">
											<td class="px-3 py-1.5 font-mono">{group.series}</td>
											<td class="px-3 py-1.5 font-mono">{group.period}</td>
											<td class="amount px-3 py-1.5">{group.count}</td>
											<td class="px-3 py-1.5 font-mono">
												{group.series}
												{group.first_number}{group.count > 1
													? ` – ${group.series} ${group.first_number + group.count - 1}`
													: ''}
											</td>
										</tr>
									{/each}
								</tbody>
							</table>
						</div>
					{/if}
					{#if plan.cash_closings.length > 0}
						<Alert.Root role="alert">
							<Alert.Title>{t.cashMethod.stillDue(plan.cash_closings.join(', '))}</Alert.Title>
							<Alert.Description>
								<p>
									{t.cashMethod.dueBody}
									<a
										class="underline underline-offset-4"
										href={resolve('/c/[company]/fiscal-years', { company: params.company })}
									>
										{t.cashMethod.dueLink}
									</a>
								</p>
							</Alert.Description>
						</Alert.Root>
					{/if}
					<div>
						<Button type="button" onclick={() => (confirmOpen = true)}>
							{p.post(plan.date)}
						</Button>
					</div>
				</div>
			{/if}
		</section>
	{/if}
</div>

<Dialog.Root bind:open={confirmOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{plan ? p.confirmTitle(plan.date) : ''}</Dialog.Title>
			<Dialog.Description>
				{plan ? p.confirmBody(plan.total) : ''}
			</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<!-- The safe answer is the one that is there to press. -->
			<Button type="button" variant="outline" autofocus onclick={() => (confirmOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" disabled={posting} onclick={post}>{p.confirm}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
