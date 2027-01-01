<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Somebody else saved the voucher that is being changed here: what is saved
now beside what the form says, for the parts where they differ, and the
choice between them. Design: docs/design/21-real-time.md, section 4.
-->
<script lang="ts">
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, zero } from '#lib/money.js';
	import type { VatPeriod } from '#lib/vat/periods.js';
	import { periodName } from '#lib/vat/periods.js';
	import { differing, type Collision, type Part } from '#lib/vouchers/collision.js';
	import {
		isEmptyLine,
		lineAmount,
		type Draft,
		type DraftContext,
		type DraftLine
	} from '#lib/vouchers/draft.js';

	let {
		who,
		found,
		mine,
		theirs,
		context,
		vatPeriods = [],
		ontheirs,
		onmine
	}: {
		/** Whose change it was, as it is to be said. */
		who: string;
		found: Collision;
		mine: Draft;
		theirs: Draft;
		context: DraftContext;
		vatPeriods?: readonly VatPeriod[];
		ontheirs: () => void;
		onmine: () => void;
	} = $props();

	const l = $derived(i18n.t.live.collision);
	const t = $derived(i18n.t);

	/* The parts where what is saved and what is here say different things. */
	const shown = $derived(differing(mine, theirs));

	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	function lineText(line: DraftLine): string {
		const account = context.accounts.get(line.account);
		const amount = lineAmount(line);
		return [
			account ? `${account.number} ${account.name}` : '?',
			amount === null
				? [line.debit, line.credit].filter(Boolean).join(' / ')
				: amount > zero
					? `${t.common.debit} ${show(amount)}`
					: `${t.common.credit} ${show(-amount)}`,
			line.text.trim()
		]
			.filter(Boolean)
			.join(', ');
	}

	function texts(draft: Draft, part: Part): string[] {
		switch (part) {
			case 'lines': {
				const lines = draft.lines.filter((line) => !isEmptyLine(line)).map(lineText);
				return lines.length > 0 ? lines : [l.noLines];
			}
			case 'vatPeriod': {
				const key = draft.vatPeriod ?? '';
				const period = vatPeriods.find((one) => one.key === key);
				return [period ? periodName(period, i18n.language) : key || '–'];
			}
			default:
				return [draft[part].trim() || '–'];
		}
	}
</script>

<Alert.Root role="alert" class="border-amber-600/50" data-collision>
	<Alert.Title>{l.title(who)}</Alert.Title>
	<Alert.Description class="flex flex-col gap-3">
		<p>{l.intro}</p>
		<div class="w-full overflow-x-auto">
			<table class="w-full text-left text-sm">
				<thead>
					<tr class="border-b">
						<th scope="col" class="py-1 pr-4 font-medium">{l.part}</th>
						<th scope="col" class="py-1 pr-4 font-medium">{l.theirs}</th>
						<th scope="col" class="py-1 font-medium">{l.mine}</th>
					</tr>
				</thead>
				<tbody>
					{#each shown as part (part)}
						<tr class="border-b align-top last:border-0" data-part={part}>
							<th scope="row" class="py-1 pr-4 font-normal text-muted-foreground">
								{l.parts[part]}
							</th>
							<td class="py-1 pr-4">
								{#each texts(theirs, part) as text, index (index)}<div>{text}</div>{/each}
							</td>
							<td class="py-1">
								{#if found.mine.includes(part)}
									{#each texts(mine, part) as text, index (index)}<div>{text}</div>{/each}
								{:else}
									<span class="text-muted-foreground">{l.untouched}</span>
								{/if}
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		<div class="flex flex-wrap gap-x-6 gap-y-3">
			<div class="flex max-w-sm flex-col gap-1">
				<Button type="button" variant="outline" onclick={onmine} data-keep-mine>
					{l.keepMine}
				</Button>
				<p class="text-xs text-muted-foreground">{l.keepMineHelp}</p>
			</div>
			<div class="flex max-w-sm flex-col gap-1">
				<Button type="button" variant="outline" onclick={ontheirs} data-take-theirs>
					{l.takeTheirs}
				</Button>
				<p class="text-xs text-muted-foreground">{l.takeTheirsHelp}</p>
			</div>
		</div>
	</Alert.Description>
</Alert.Root>
