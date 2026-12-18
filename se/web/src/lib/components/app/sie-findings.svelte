<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What was found in a SIE file, the same thing said once with all that it
is about: the voucher, the account or the amount, and the line in the file.
-->
<script lang="ts">
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { byCode, detailOf, type SieFinding } from '#lib/sie/import.js';

	let { findings, weight }: { findings: readonly SieFinding[]; weight: SieFinding['weight'] } =
		$props();

	const s = $derived(i18n.t.sie);
	const groups = $derived(byCode(findings, weight));
	const textOf = (code: string) =>
		code in s.findings
			? s.findings[code as keyof typeof s.findings]
			: `${s.unknownFinding} (${code})`;
	const about = (one: SieFinding) =>
		[detailOf(one, i18n.language), one.line ? `(${s.onLine(one.line)})` : '']
			.filter(Boolean)
			.join(' ');
</script>

<ul class="flex list-outside list-disc flex-col gap-1 pl-5 text-sm">
	{#each groups as { code, items } (code)}
		<li data-finding={code}>
			{textOf(code)}
			{#if items.length === 1}
				{about(items[0])}
			{:else}
				<ul class="list-none">
					{#each items as one, index (index)}<li>{about(one)}</li>{/each}
				</ul>
			{/if}
		</li>
	{/each}
</ul>
