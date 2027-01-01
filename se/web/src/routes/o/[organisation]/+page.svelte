<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The address of an organisation's own page to sign in at: /o/{short name}.
Nobody is signed in while the page to sign in at is shown (the layout
shows it, with the organisation's sign-in services). One who is signed in
gets here afterwards, or by following the address: the organisation is
chosen, if it is theirs, and the start is shown.
Design: docs/design/24-organisations-and-operation.md, section 2.3.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import * as Card from '#lib/components/ui/card/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { organisationOfAddress, session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const o = $derived(t.organisations);
	let refused = $state(false);

	onMount(async () => {
		const named = organisationOfAddress(location.pathname);
		try {
			if (!named) throw new Error('no organisation');
			if (session.organisation?.short_name !== named) await session.chooseOrganisation(named);
		} catch {
			refused = true;
			return;
		}
		await goto(resolve('/(desk)'), { replaceState: true });
	});
</script>

<svelte:head><title>{t.app.name}</title></svelte:head>

<main id="main" class="flex min-h-svh items-start justify-center bg-muted/40 p-4 sm:items-center">
	{#if refused}
		<Card.Root class="w-full max-w-md">
			<Card.Header>
				<Card.Title><h1 class="text-lg">{o.notMemberTitle}</h1></Card.Title>
				<Card.Description>{o.notMemberBody}</Card.Description>
			</Card.Header>
			<Card.Footer>
				<a class="text-sm underline underline-offset-2" href={resolve('/(desk)')}>{o.toStart}</a>
			</Card.Footer>
		</Card.Root>
	{:else}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{/if}
</main>
