<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

On a page that shows one thing: tells the others that this window is at
it, and says who else is. Design: docs/design/21-real-time.md.
-->
<script lang="ts">
	import UsersIcon from '@lucide/svelte/icons/users';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { here, live } from '#lib/live/live.svelte.js';

	let {
		resource,
		editing = false
	}: {
		/** What the page shows, named as in the events: "vouchers/ID". */
		resource: string;
		/** It can be changed here, and what is written may be lost. */
		editing?: boolean;
	} = $props();

	const l = $derived(i18n.t.live);

	here(
		() => resource,
		() => editing
	);

	const company = $derived(live.at(resource));
	const changing = $derived(company.people.filter((one) => one.editing));
	const looking = $derived(company.people.filter((one) => !one.editing));
	const lines = $derived(
		[
			changing.length > 0 ? l.alsoEditing(l.and(changing.map((one) => one.name))) : '',
			looking.length > 0 ? l.alsoOpen(l.and(looking.map((one) => one.name))) : '',
			company.ownOtherEditing ? l.ownOtherEditing : company.ownOtherWindow ? l.ownOther : ''
		].filter((line) => line !== '')
	);
</script>

{#if lines.length > 0}
	<div
		class="flex items-start gap-2 rounded-md border px-3 py-2 text-sm {changing.length > 0 ||
		company.ownOtherEditing
			? 'border-amber-600/50 bg-amber-500/10'
			: 'bg-muted/50'}"
		role="status"
		data-presence={changing.length > 0 ? 'editing' : 'open'}
	>
		<UsersIcon class="mt-0.5 size-4 shrink-0" aria-hidden="true" />
		<div class="flex flex-col gap-0.5">
			{#each lines as line (line)}
				<p>{line}</p>
			{/each}
		</div>
	</div>
{/if}
