<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The recovery codes of a second factor, the one time they are shown: to
write down or to copy. The client puts them nowhere else.
-->
<script lang="ts">
	import CopyIcon from '@lucide/svelte/icons/copy';
	import { toast } from 'svelte-sonner';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { codesAsText } from '#lib/two-factor.js';

	let { codes }: { codes: readonly string[] } = $props();

	const t = $derived(i18n.t);
	const f = $derived(t.twoFactor);

	async function copy() {
		try {
			await navigator.clipboard.writeText(codesAsText(f.codesHeading, codes));
			toast.success(t.desk.copied);
		} catch {
			// No clipboard to write to: the list is selected instead, for the
			// user to copy.
			const list = document.getElementById('recovery-codes');
			if (list) getSelection()?.selectAllChildren(list);
		}
	}
</script>

<section class="flex flex-col gap-3" aria-labelledby="recovery-codes-title">
	<h3 id="recovery-codes-title" class="text-sm font-semibold" tabindex="-1">
		{f.codesTitle}
	</h3>
	<p class="text-sm text-muted-foreground">{f.codesHelp}</p>
	<ul
		id="recovery-codes"
		class="grid max-w-md grid-cols-1 gap-x-6 gap-y-1 rounded-md border bg-muted/40 px-4 py-3 font-mono text-sm sm:grid-cols-2"
	>
		{#each codes as code (code)}
			<li>{code}</li>
		{/each}
	</ul>
	<div>
		<Button type="button" variant="outline" class="gap-2" onclick={copy}>
			<CopyIcon aria-hidden="true" />
			{f.copyCodes}
		</Button>
	</div>
</section>
