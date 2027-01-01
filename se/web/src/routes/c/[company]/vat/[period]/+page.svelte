<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The VAT report for a period, and the reporting of it: the VAT is moved to
the settlement account, the period is posted and what was declared is
kept. All of that is shown first, and it is done with what was shown.
Nothing is sent to Skatteverket: the file is uploaded and signed there.
-->
<script lang="ts">
	import DownloadIcon from '@lucide/svelte/icons/download';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteURLSearchParams } from 'svelte/reactivity';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ReportOutput from '#lib/components/app/report-output.svelte';
	import VatBoxesTable from '#lib/components/app/vat-boxes-table.svelte';
	import VatState from '#lib/components/app/vat-state.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount, formatApi, fromApi, zero } from '#lib/money.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import { fileAddress, lastReturn, periodName, type VatReport } from '#lib/vat/periods.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const howToUpload =
		'https://www.skatteverket.se/foretag/moms/deklareramoms/lamnamomsdeklarationviafilietjansten.4.2fb39afe18dabf1e4d223cc.html';

	const t = $derived(i18n.t);
	const v = $derived(t.vat);
	const r = $derived(v.report);
	const list = $derived(resolve('/c/[company]/vat', { company: params.company }));
	const mayReport = $derived(company.can('posting.lock'));

	/* What is shown is in the address, as for the other reports. */
	const drafts = $derived(page.url.searchParams.get('drafts') === '1');
	const accounts = $derived(page.url.searchParams.get('accounts') !== '0');
	const all = $derived(page.url.searchParams.get('boxes') === 'all');

	function set(name: string, value: string) {
		const query = new SvelteURLSearchParams(page.url.searchParams.toString());
		if (value) query.set(name, value);
		else query.delete(name);
		const text = query.toString();
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(page.url.pathname + (text ? `?${text}` : ''), { replace: true, reset: false });
	}

	/* The report twice: with what is posted, as reports are shown, and with
	 * the preliminary vouchers too, which is what would be reported. */
	let posted = $state<VatReport | null>(null);
	let plan = $state<VatReport | null>(null);
	let failure = $state('');
	let asked = 0;

	const shown = $derived(drafts ? plan : posted);
	const name = $derived(plan ? periodName(plan.period, i18n.language) : '');
	const title = $derived(plan ? v.reportTitle(name) : v.title);

	async function load() {
		const mine = ++asked;
		const read = (query: { posted?: boolean }) =>
			unwrap(
				api.GET('/companies/{company}/vat/periods/{period}', {
					params: { path: { company: params.company, period: params.period }, query }
				})
			);
		try {
			const both = await Promise.all([read({ posted: true }), read({})]);
			if (mine !== asked) return;
			[posted, plan] = both;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void [params.company, params.period];
		untrack(() => {
			posted = plan = null;
			done = null;
			void load();
		});
	});

	const stops = $derived((plan?.remarks ?? []).filter((remark) => remark.stops));
	const notes = $derived((shown?.remarks ?? []).filter((remark) => !remark.stops));
	const filing = $derived(plan?.filing);
	const hindrances = $derived(filing?.hindrances ?? []);
	const ready = $derived(filing !== undefined && hindrances.length === 0 && stops.length === 0);
	const unchanged = $derived(hindrances.some((one) => one.code === 'vat.unchanged'));
	/* Of what is in the way, what is shown as a list of things to put right. */
	const toSettle = $derived(
		hindrances.filter(
			(one) => !['vat.unchanged', 'vat.period-not-ended', 'vat.check-failed'].includes(one.code)
		)
	);
	/* Without these the server has no file to give, not even a draft. */
	const draftable = $derived(
		!hindrances.some((one) =>
			['vat.organisation-number-missing', 'vat.currency-not-sek'].includes(one.code)
		)
	);
	const last = $derived(plan ? lastReturn(plan.period) : undefined);

	const reasonOf = (one: Schemas['VatHindrance']) =>
		i18n.error(one.code) + (one.code === 'vat.posting-refused' ? ` ${one.detail}` : '');
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const whole = (text: string) => formatApi(text, { language: i18n.language, decimals: 0 });

	function toPay(text: string): string {
		const amount = fromApi(text);
		if (amount === zero) return r.nothing;
		const kronor = formatAmount(amount < zero ? -amount : amount, {
			language: i18n.language,
			decimals: 0
		});
		return amount > zero ? r.toPay(kronor) : r.toReceive(kronor);
	}

	/* --- Reporting it ---------------------------------------------------- */

	let confirmOpen = $state(false);
	let reporting = $state(false);
	let reportFailure = $state('');
	/** The return that was just made here, to say what comes next. */
	let done = $state<Schemas['VatReturn'] | null>(null);

	async function report() {
		if (!filing || reporting) return;
		reporting = true;
		reportFailure = '';
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/vat/periods/{period}/returns', {
					params: {
						path: { company: params.company, period: params.period },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { plan_etag: filing.etag }
				})
			);
			confirmOpen = false;
			done = made.return;
			// The books are locked further on: the rest of the client is told.
			await Promise.all([company.open(params.company), load()]);
			await tick();
			document.getElementById('vat-done')?.focus();
		} catch (error) {
			const problem = describeFailure(error);
			confirmOpen = false;
			if (problem.conflict) {
				// Something was entered or changed since the report was shown.
				toast.error(r.planChanged);
			} else reportFailure = problem.message;
			await load();
		} finally {
			reporting = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['vat', 'vouchers', 'accounts'],
		() => load()
	);
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-6">
	<div class="flex flex-col gap-2">
		<p>
			<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{v.backToList}</a>
		</p>
		<div class="flex flex-wrap items-center gap-3">
			<h1 class="text-xl font-semibold">
				{title}
			</h1>
			{#if plan}<VatState period={plan.period} />{/if}
		</div>
		{#if plan}
			<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
				<dt class="text-muted-foreground">{v.days}</dt>
				<dd class="font-mono">{plan.period.start} – {plan.period.end}</dd>
				<dt class="text-muted-foreground">{v.due}</dt>
				<dd class={plan.period.due ? 'font-mono' : ''}>{plan.period.due ?? v.dueWithTaxReturn}</dd>
			</dl>
		{/if}
	</div>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if done}
		<Alert.Root id="vat-done" role="status" tabindex={-1} class="outline-none">
			<Alert.Title>{r.done(name)}</Alert.Title>
			<Alert.Description class="flex flex-col items-start gap-2">
				<p>{r.nextStep}</p>
				<div class="flex flex-wrap items-center gap-4">
					<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API, and another site -->
					<Button
						class="no-underline!"
						href={fileAddress(params.company, params.period, done.number)}
						download
						data-sveltekit-reload
					>
						<DownloadIcon aria-hidden="true" />
						{v.getFile}
					</Button>
					<a class="text-primary underline underline-offset-4" href={howToUpload} rel="noreferrer">
						{v.howToUpload}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				</div>
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !plan || !shown}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else}
		<section class="flex flex-col gap-3" aria-label={v.reportCaption(name)}>
			<search class="flex flex-wrap items-center gap-4" aria-label={t.reports.controls}>
				<label class="flex h-8 items-center gap-2 text-sm">
					<input
						type="checkbox"
						class="size-4"
						checked={drafts}
						onchange={(event) => set('drafts', event.currentTarget.checked ? '1' : '')}
					/>
					{t.reports.includeDrafts}
				</label>
				<label class="flex h-8 items-center gap-2 text-sm">
					<input
						type="checkbox"
						class="size-4"
						checked={accounts}
						onchange={(event) => set('accounts', event.currentTarget.checked ? '' : '0')}
					/>
					{t.reports.statements.showAccounts}
				</label>
				<label class="flex h-8 items-center gap-2 text-sm">
					<input
						type="checkbox"
						class="size-4"
						checked={all}
						onchange={(event) => set('boxes', event.currentTarget.checked ? 'all' : '')}
					/>
					{v.allBoxes}
				</label>
				<ReportOutput
					companyId={params.company}
					address={pdfAddress(
						`/vat/periods/${params.period}`,
						{ posted: drafts ? undefined : true, accounts: accounts ? undefined : false },
						i18n.language
					)}
					{title}
					period={`${plan.period.start} – ${plan.period.end}`}
				/>
			</search>
			<VatBoxesTable companyId={params.company} report={shown} {accounts} {all} />
		</section>

		{#if notes.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="vat-remarks">
				<h2 id="vat-remarks" class="text-base font-semibold">{v.remarksTitle}</h2>
				{@render remarks(notes)}
			</section>
		{/if}

		{#if shown.moved.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="vat-moved">
				<h2 id="vat-moved" class="text-base font-semibold">{v.movedTitle}</h2>
				<p class="text-sm text-muted-foreground">{v.movedHelp}</p>
				{@render vouchers(shown.moved)}
			</section>
		{/if}

		{#if shown.transfers.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="vat-transfers">
				<h2 id="vat-transfers" class="text-base font-semibold">{v.transfersTitle}</h2>
				<p class="text-sm text-muted-foreground">{v.transfersHelp}</p>
				{@render vouchers(shown.transfers)}
			</section>
		{/if}

		<section class="flex flex-col gap-3" aria-labelledby="vat-report-it">
			<h2 id="vat-report-it" class="text-base font-semibold">
				{plan.period.state === 'changed' ? r.again : r.title}
			</h2>
			{#if unchanged}
				<p class="text-sm text-muted-foreground">{r.unchanged}</p>
			{:else}
				<p class="text-sm text-muted-foreground">
					{plan.period.state === 'changed' ? r.changed : r.intro}
				</p>
				{#if !plan.period.ended}
					<p class="text-sm">{r.notYet(plan.period.end)}</p>
				{/if}
				{#if stops.length > 0}
					<Alert.Root variant="destructive" role="note">
						<Alert.Title>{v.stopsTitle}</Alert.Title>
						<Alert.Description>{@render remarks(stops)}</Alert.Description>
					</Alert.Root>
				{/if}
				{#if toSettle.length > 0}
					<Alert.Root role="note">
						<Alert.Title>{r.hindered}</Alert.Title>
						<Alert.Description>
							<ul class="list-inside list-disc">
								{#each toSettle as one (one.code)}<li>{reasonOf(one)}</li>{/each}
							</ul>
						</Alert.Description>
					</Alert.Root>
				{/if}
				{#if reportFailure}
					<Alert.Root variant="destructive" role="alert">
						<Alert.Description>{reportFailure}</Alert.Description>
					</Alert.Root>
				{/if}
				{#if ready && mayReport}
					<div>
						<Button type="button" onclick={() => (confirmOpen = true)}>{r.open}</Button>
					</div>
				{/if}
			{/if}
			{#if draftable && !unchanged}
				<p>
					<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API -->
					<a
						class="text-sm text-primary underline underline-offset-4"
						href={fileAddress(params.company, params.period)}
						download
						data-sveltekit-reload
					>
						{v.draftFile}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				</p>
			{/if}
		</section>

		{#if plan.period.returns.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="vat-returns">
				<h2 id="vat-returns" class="text-base font-semibold">{v.returnsTitle}</h2>
				<div class="overflow-x-auto rounded-lg border">
					<table class="w-full text-sm">
						<caption class="sr-only">{v.returnsCaption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-2 font-medium">{v.returnNumber}</th>
								<th scope="col" class="px-3 py-2 font-medium">{v.madeAt}</th>
								<th scope="col" class="px-3 py-2 font-medium">{v.madeBy}</th>
								<th scope="col" class="amount px-3 py-2 font-medium">{v.toPay}</th>
								<th scope="col" class="px-3 py-2 font-medium">{v.voucher}</th>
								<th scope="col" class="px-3 py-2 font-medium">{v.file}</th>
							</tr>
						</thead>
						<tbody>
							{#each plan.period.returns as one (one.number)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-2 text-left font-medium whitespace-nowrap">
										{one.number}
										{#if one !== last}
											<Badge variant="outline" class="ml-2">{v.replaced}</Badge>
										{/if}
									</th>
									<td class="px-3 py-2 font-mono whitespace-nowrap">{localMoment(one.made_at)}</td>
									<td class="px-3 py-2">{one.made_by ?? ''}</td>
									<td class="amount px-3 py-2">
										{whole(one.boxes.find((box) => box.number === '49')?.declared ?? '0')}
									</td>
									<td class="px-3 py-2">
										{#if one.voucher}
											<a
												class="text-primary underline underline-offset-4"
												href={resolve('/c/[company]/vouchers/[voucher]', {
													company: params.company,
													voucher: one.voucher
												})}
												aria-label={v.openTransfer(one.number)}
											>
												{v.voucher}
											</a>
										{/if}
									</td>
									<td class="px-3 py-2 whitespace-nowrap">
										<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API -->
										<a
											class="text-primary underline underline-offset-4"
											href={fileAddress(params.company, params.period, one.number)}
											download
											data-sveltekit-reload
											title="SHA-256: {one.sha256}"
											aria-label={v.getFileOf(one.number)}
										>
											{v.getFile}
										</a>
										<!-- eslint-enable svelte/no-navigation-without-resolve -->
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
				<p class="text-xs text-muted-foreground">{v.returnsHelp}</p>
			</section>
		{/if}
	{/if}
</div>

{#snippet remarks(items: VatReport['remarks'])}
	<ul class="flex list-inside list-disc flex-col gap-1 text-sm">
		{#each items as remark (remark.code)}
			<li data-remark={remark.code}>
				{remark.text}
				{#if remark.code === 'cash-closing-due'}
					<a
						class="underline underline-offset-4"
						href={resolve('/c/[company]/fiscal-years', { company: params.company })}
					>
						{t.cashMethod.dueLink}
					</a>
				{/if}
				{#if remark.count}{v.remarkCount(remark.count)}{/if}
				{#if remark.accounts.length > 0}
					<ul class="ml-6 list-none">
						{#each remark.accounts as account (account.account)}
							<li>
								<span class="font-mono">{account.number}</span>
								{account.name}:
								<span class="amount">{show(fromApi(account.amount))}</span>
							</li>
						{/each}
					</ul>
				{/if}
			</li>
		{/each}
	</ul>
{/snippet}

{#snippet vouchers(items: Schemas['VatVoucher'][])}
	<ul class="flex flex-col gap-1 text-sm">
		{#each items as one (one.id)}
			<li>
				<a
					class="text-primary underline underline-offset-4"
					href={resolve('/c/[company]/vouchers/[voucher]', {
						company: params.company,
						voucher: one.id
					})}
				>
					{one.voucher ?? t.posting.unposted}, {one.date}
				</a>
				{one.text}
			</li>
		{/each}
	</ul>
{/snippet}

<Dialog.Root bind:open={confirmOpen}>
	<Dialog.Content
		class="max-h-[calc(100dvh-2rem)] overflow-y-auto sm:max-w-xl"
		onOpenAutoFocus={(event: Event) => {
			// The safe answer is the one that is there to press, and not the
			// table before it, which takes the focus to be scrolled.
			event.preventDefault();
			document.getElementById('vat-cancel')?.focus();
		}}
	>
		<Dialog.Header>
			<Dialog.Title>{r.confirmTitle(name)}</Dialog.Title>
			<Dialog.Description>{r.confirmBody}</Dialog.Description>
		</Dialog.Header>
		{#if plan && filing}
			<div class="flex flex-col gap-3 text-sm">
				<p class="font-semibold">{toPay(plan.period.to_pay)}</p>
				<p>{r.posts(filing.to_post, plan.period.end)}</p>
				{#if filing.transfer.length > 0 && filing.transfer_date}
					<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
					<div
						class="overflow-x-auto rounded-lg border"
						role="region"
						aria-labelledby="vat-transfer-caption"
						tabindex="0"
					>
						<table class="w-full text-sm">
							<caption id="vat-transfer-caption" class="px-3 py-2 text-left text-muted-foreground">
								{r.transfer(filing.transfer_date)}
							</caption>
							<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
								<tr class="border-y">
									<th scope="col" class="px-3 py-1.5 font-medium">{t.vouchers.account}</th>
									<th scope="col" class="amount px-3 py-1.5 font-medium">{t.common.debit}</th>
									<th scope="col" class="amount px-3 py-1.5 font-medium">{t.common.credit}</th>
								</tr>
							</thead>
							<tbody>
								{#each filing.transfer as line (line.account)}
									{@const amount = fromApi(line.amount)}
									<tr class="border-b last:border-b-0">
										<th scope="row" class="px-3 py-1.5 text-left font-normal">
											<span class="font-mono">{line.number}</span>
											{line.name}
										</th>
										<td class="amount px-3 py-1.5">{amount > zero ? show(amount) : ''}</td>
										<td class="amount px-3 py-1.5">{amount < zero ? show(-amount) : ''}</td>
									</tr>
								{/each}
							</tbody>
						</table>
					</div>
				{:else}
					<p>{r.noTransfer}</p>
				{/if}
				<p class="text-muted-foreground">{r.notFiled}</p>
			</div>
		{/if}
		<Dialog.Footer>
			<Button id="vat-cancel" type="button" variant="outline" onclick={() => (confirmOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" disabled={reporting} onclick={report}>{r.confirm}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
