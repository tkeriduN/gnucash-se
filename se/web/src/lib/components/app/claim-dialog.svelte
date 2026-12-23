<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What is in a request to the tax agency for ROT or RUT: what is asked for
on behalf of each buyer, as it stands in the file.
-->
<script lang="ts">
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';

	let { companyId }: { companyId: string } = $props();

	const t = $derived(i18n.t);
	const h = $derived(t.houseWork);
	const show = (text: string) => formatApi(text, { language: i18n.language });

	let open = $state(false);
	let name = $state('');
	let claim = $state.raw<Schemas['HouseWorkClaim'] | null>(null);
	let failure = $state('');

	export async function openWith(row: Schemas['HouseWorkClaimRow']) {
		name = row.name;
		claim = null;
		failure = '';
		open = true;
		try {
			claim = await unwrap(
				api.GET('/companies/{company}/house-work/claims/{claim}', {
					params: { path: { company: companyId, claim: row.id } }
				})
			);
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	const place = (one: Schemas['HouseWorkCase']) =>
		one.property ?? [one.association, one.apartment].filter(Boolean).join(' ');
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-4xl">
		<Dialog.Header>
			<Dialog.Title>{name}</Dialog.Title>
			<Dialog.Description>
				{claim ? h.madeBy(localMoment(claim.made_at), claim.made_by ?? '') : t.app.loading}
			</Dialog.Description>
		</Dialog.Header>
		{#if failure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if claim}
			<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
			<div
				class="overflow-x-auto rounded-lg border"
				role="region"
				aria-labelledby="claim-cases"
				tabindex="0"
			>
				<table class="w-full min-w-[46rem] text-sm">
					<caption id="claim-cases" class="sr-only">{h.buyersShort}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-2 py-2 font-medium">{h.buyer}</th>
							<th scope="col" class="px-2 py-2 font-medium">{t.invoices.number}</th>
							{#if claim.kind === 'rot'}
								<th scope="col" class="px-2 py-2 font-medium">{h.place}</th>
							{/if}
							<th scope="col" class="px-2 py-2 font-medium">{h.paidOn}</th>
							<th scope="col" class="amount px-2 py-2 font-medium">{h.costs.labour}</th>
							<th scope="col" class="amount px-2 py-2 font-medium">{h.paidOfIt}</th>
							<th scope="col" class="amount px-2 py-2 font-medium">{h.claimed}</th>
						</tr>
					</thead>
					<tbody>
						{#each claim.cases as one, index (index)}
							<tr class="border-b align-top last:border-b-0">
								<th scope="row" class="px-2 py-1 text-left font-normal">
									{one.name}
									<span class="block font-mono text-xs text-muted-foreground">
										{one.personal_number}
									</span>
								</th>
								<td class="px-2 py-1 font-mono">{one.number}</td>
								{#if claim.kind === 'rot'}<td class="px-2 py-1">{place(one)}</td>{/if}
								<td class="px-2 py-1 font-mono">{one.paid_on}</td>
								<td class="amount px-2 py-1">{show(one.labour)}</td>
								<td class="amount px-2 py-1">{show(one.paid)}</td>
								<td class="amount px-2 py-1">{show(one.amount)}</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
		{/if}
	</Dialog.Content>
</Dialog.Root>
