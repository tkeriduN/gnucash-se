<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The boxes of a VAT report under the parts of the form, each with the
accounts that are counted in it: what the books say, and what is declared
of it in whole kronor.
-->
<script lang="ts">
	import { resolve } from '$app/paths';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { writeQuery } from '#lib/reports/period.js';
	import { bySection, isUsed, periodName, type VatReport } from '#lib/vat/periods.js';

	type Props = {
		companyId: string;
		report: VatReport;
		/** The accounts are shown under their boxes. */
		accounts: boolean;
		/** Boxes with nothing in them are shown too. */
		all: boolean;
	};
	let { companyId, report, accounts, all }: Props = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vat);
	const parts = $derived(bySection(all ? report.boxes : report.boxes.filter(isUsed)));
	const exact = (text: string) => formatApi(text, { language: i18n.language });
	const whole = (text: string) => formatApi(text, { language: i18n.language, decimals: 0 });
	const ledgerOf = (account: string) =>
		resolve('/c/[company]/reports/ledger', { company: companyId }) +
		writeQuery(
			{ from: report.period.start, to: report.period.end, drafts: !report.posted_only },
			{ account }
		);
</script>

<!-- A wide table scrolls inside its own frame, and the keyboard has to be
     able to reach that frame to scroll it. -->
<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
<div
	class="overflow-x-auto rounded-lg border print:overflow-visible print:border-0"
	role="region"
	aria-labelledby="vat-report-caption"
	tabindex="0"
>
	<table class="w-full text-sm sm:min-w-[40rem]">
		<caption id="vat-report-caption" class="sr-only">
			{v.reportCaption(periodName(report.period, i18n.language))}
		</caption>
		<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
			<tr class="border-b">
				<th scope="col" class="w-10 px-2 py-2 font-medium sm:w-14">{v.box}</th>
				<th scope="col" class="px-2 py-2 font-medium">{v.item}</th>
				<th scope="col" class="amount px-2 py-2 font-medium sm:w-40">{v.amount}</th>
				<th scope="col" class="amount px-2 py-2 font-medium sm:w-36">
					{v.declared}
					<span class="block font-normal">{v.declaredHelp}</span>
				</th>
			</tr>
		</thead>
		{#each parts as part (part.section)}
			<tbody>
				{#if part.section !== 'total'}
					<tr class="border-b bg-muted/25">
						<th scope="rowgroup" colspan="4" class="px-2 py-1 text-left font-semibold">
							{v.sections[part.section]}
						</th>
					</tr>
				{/if}
				{#each part.boxes as box (box.number)}
					{@const total = part.section === 'total'}
					<tr class={['border-b', total && 'bg-muted/50 font-semibold']} data-box={box.number}>
						<td class="px-2 py-1 font-mono">{box.number}</td>
						<th scope="row" class={['px-2 py-1 text-left', !total && 'font-medium']}>
							{box.title}
						</th>
						<td class="amount px-2 py-1">{total ? '' : exact(box.amount)}</td>
						<td class="amount px-2 py-1">{whole(box.declared)}</td>
					</tr>
					{#if accounts}
						{#each box.accounts as account (account.account)}
							<tr class="border-b text-muted-foreground" data-account={account.number}>
								<td></td>
								<th scope="row" class="py-1 pr-2 pl-2 text-left font-normal sm:pl-6">
									<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in ledgerOf -->
									<a
										class="underline-offset-2 hover:underline"
										href={ledgerOf(account.account)}
										aria-label={t.reports.trialBalance.openLedger(
											`${account.number} ${account.name}`.trim()
										)}
									>
										<span class="font-mono">{account.number}</span>
										{account.name}
									</a>
									<!-- eslint-enable svelte/no-navigation-without-resolve -->
								</th>
								<td class="amount px-2 py-1">{exact(account.amount)}</td>
								<td></td>
							</tr>
						{/each}
					{/if}
				{/each}
			</tbody>
		{/each}
	</table>
</div>
