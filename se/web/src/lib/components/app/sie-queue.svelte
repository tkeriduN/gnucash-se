<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Several SIE files in the order that they are imported in, how far each one
has come, and why one is left out.
-->
<script lang="ts">
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Entry } from '#lib/sie/queue.js';

	let { entries }: { entries: readonly Entry[] } = $props();

	const q = $derived(i18n.t.sie.queue);
	const stateOf = (one: Entry) => {
		if (one.state === 'left-out') return one.reason ? q.reasons[one.reason] : '';
		return one.state === 'done' && one.number ? q.doneAs(one.number) : q.states[one.state];
	};
</script>

<section class="flex flex-col gap-2" aria-labelledby="sie-queue">
	<h2 id="sie-queue" class="text-base font-semibold">{q.title}</h2>
	<p class="text-sm text-muted-foreground">{q.help}</p>
	<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
	<div class="overflow-x-auto rounded-lg border" role="region" aria-label={q.title} tabindex="0">
		<table class="w-full text-sm">
			<caption class="sr-only">{q.title}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="px-3 py-2 font-medium">{q.file}</th>
					<th scope="col" class="px-3 py-2 font-medium">{q.year}</th>
					<th scope="col" class="px-3 py-2 font-medium">{q.state}</th>
				</tr>
			</thead>
			<tbody>
				{#each entries as one (one.key)}
					<tr
						class="border-b align-top last:border-b-0"
						data-state={one.state}
						aria-current={one.state === 'current' ? 'step' : undefined}
					>
						<th scope="row" class="px-3 py-2 text-left font-normal wrap-anywhere">{one.name}</th>
						<td class="px-3 py-2">
							{#if one.start && one.end}
								<span class="font-mono whitespace-nowrap">{one.start} – {one.end}</span>
							{:else}
								<span class="text-muted-foreground">{q.noYear}</span>
							{/if}
						</td>
						<td class="px-3 py-2 {one.state === 'current' ? 'font-medium' : ''}">{stateOf(one)}</td>
					</tr>
				{/each}
			</tbody>
		</table>
	</div>
</section>
