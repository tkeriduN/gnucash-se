<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What was found in a SIE file. Each kind of finding is said once, with how
many there are and what it is about: balances, the numbers of vouchers, or
nothing in the books. What each of them is, the voucher, the account or the
amount, and the line in the file, is there to unfold.
-->
<script lang="ts">
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		detailOf,
		groupsOf,
		type FindingGroup,
		type SieCheck,
		type SieFinding
	} from '#lib/sie/import.js';

	type Props = {
		check: SieCheck;
		weight: SieFinding['weight'];
		/** So many or fewer are unfolded from the start. */
		unfold?: number;
	};
	let { check, weight, unfold = 0 }: Props = $props();

	const s = $derived(i18n.t.sie);
	const groups = $derived(groupsOf(check, weight));
	const textOf = (code: string) =>
		code in s.findings
			? s.findings[code as keyof typeof s.findings]
			: `${s.unknownFinding} (${code})`;
	const about = (one: SieFinding) =>
		[detailOf(one, i18n.language), one.line ? `(${s.onLine(one.line)})` : '']
			.filter(Boolean)
			.join(' ');
</script>

{#snippet heading(group: FindingGroup)}
	<span>{textOf(group.code)}</span>
	{#if group.count > 1}
		<span class="font-medium whitespace-nowrap">{s.findingCount(group.count)}</span>
	{/if}
{/snippet}

<ul class="flex flex-col gap-2 text-sm">
	{#each groups as group (group.code)}
		<li data-finding={group.code} class="flex flex-wrap items-start gap-x-3 gap-y-1">
			<div class="min-w-0 flex-1 basis-72 break-words">
				{#if group.count === 1}
					{@render heading(group)}
					{#each group.items as one, index (index)}
						<span>{about(one)}</span>
					{/each}
				{:else}
					<details open={group.count <= unfold}>
						<summary class="cursor-pointer">{@render heading(group)}</summary>
						<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
						<div
							class="mt-1 max-h-72 overflow-y-auto rounded-md border px-3 py-1.5"
							role="region"
							aria-label={textOf(group.code)}
							tabindex="0"
						>
							<ul class="text-foreground">
								{#each group.items as one, index (index)}<li>{about(one)}</li>{/each}
							</ul>
							{#if group.count > group.items.length}
								<p class="text-muted-foreground">{s.more(group.count - group.items.length)}</p>
							{/if}
						</div>
					</details>
				{/if}
			</div>
			{#if weight !== 'stops'}
				<Badge variant={group.effect === 'balances' ? 'secondary' : 'outline'}>
					{s.effects[group.effect]}
				</Badge>
			{/if}
		</li>
	{/each}
</ul>
