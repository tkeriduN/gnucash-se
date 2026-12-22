<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Whether the balances come out right: what the file says that the year ends
with, against what its vouchers come to, and what it opens with against
what stands here. It is the first thing that somebody who moves in asks.
-->
<script lang="ts">
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi, fromApi, toApi } from '#lib/money.js';
	import type { SieCheck } from '#lib/sie/import.js';

	let { found }: { found: SieCheck['reconciliation'] } = $props();

	const v = $derived(i18n.t.sie.verdict);
	const inFile = $derived(i18n.t.sie.plan.inFile);
	const show = (amount: string) => formatApi(amount, { language: i18n.language });
	const apart = (one: SieCheck['reconciliation']['differences'][number]) =>
		show(toApi(fromApi(one.here) - fromApi(one.in_file)));

	const said = $derived.by((): [title: string, body: string] => {
		switch (found.closing) {
			case 'agrees':
				return [v.agrees, v.agreesBody(found.compared)];
			case 'differs':
				return [v.differs(found.differing), v.differsBody(found.compared)];
			case 'from-balances':
				return [v.fromBalances, v.fromBalancesBody];
			default:
				return [v.notInFile, v.notInFileBody];
		}
	});
	const opening = $derived.by(() => {
		switch (found.opening) {
			case 'agrees':
				return v.opening.agrees;
			case 'differs':
				return v.opening.differs(found.opening_differing);
			case 'from-file':
				return v.opening.fromFile;
			case 'not-in-file':
				return v.opening.notInFile;
			default:
				return '';
		}
	});
</script>

<Alert.Root
	role="note"
	data-testid="sie-verdict"
	data-closing={found.closing}
	class={found.closing === 'differs' ? 'border-warning' : ''}
>
	<Alert.Title>{said[0]}</Alert.Title>
	<Alert.Description class="flex flex-col gap-2 [&_p:not(:last-child)]:mb-0">
		<p>{said[1]}</p>
		{#if found.differences.length > 0}
			<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
			<div
				class="max-h-72 overflow-auto rounded-lg border text-foreground"
				role="region"
				aria-label={v.differences}
				tabindex="0"
			>
				<table class="w-full text-sm">
					<caption class="sr-only">{v.differences}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-3 py-1.5 font-medium">{i18n.t.common.account}</th>
							<th scope="col" class="amount px-3 py-1.5 font-medium">{inFile}</th>
							<th scope="col" class="amount px-3 py-1.5 font-medium">{i18n.t.sie.plan.here}</th>
							<th scope="col" class="amount px-3 py-1.5 font-medium">{v.difference}</th>
						</tr>
					</thead>
					<tbody>
						{#each found.differences as one (one.account)}
							<tr class="border-b last:border-b-0">
								<th scope="row" class="px-3 py-1 text-left font-mono font-normal">{one.account}</th>
								<td class="amount px-3 py-1">{show(one.in_file)}</td>
								<td class="amount px-3 py-1">{show(one.here)}</td>
								<td class="amount px-3 py-1">{apart(one)}</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
			{#if found.differing > found.differences.length}
				<p>{v.moreDifferences(found.differing - found.differences.length)}</p>
			{/if}
		{/if}
		{#if opening}<p>{opening}</p>{/if}
	</Alert.Description>
</Alert.Root>
