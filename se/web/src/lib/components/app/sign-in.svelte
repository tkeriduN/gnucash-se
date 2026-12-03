<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What a browser that is not logged in is shown: why, and what to do. On a
book host that runs on its own there is no password to type: whoever runs
the program lets the browser in with "gcse open".
-->
<script lang="ts">
	import * as Card from '#lib/components/ui/card/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import PreferencesMenu from './preferences-menu.svelte';

	const t = $derived(i18n.t);
	const title = $derived(
		session.state === 'ended'
			? t.session.endedTitle
			: session.state === 'code-invalid'
				? t.session.codeInvalidTitle
				: session.state === 'unreachable'
					? t.errors.network
					: t.session.needsLoginTitle
	);
	const explanation = $derived(
		session.state === 'ended'
			? t.session.ended
			: session.state === 'code-invalid'
				? t.session.codeInvalid
				: session.state === 'unreachable'
					? ''
					: t.session.needsLogin
	);
</script>

<svelte:head><title>{title} – {t.app.name}</title></svelte:head>

<div class="flex min-h-svh flex-col bg-muted/40">
	<header class="flex items-center justify-between p-4">
		<span class="text-sm font-semibold">{t.app.name}</span>
		<PreferencesMenu />
	</header>
	<main id="main" class="flex flex-1 items-center justify-center p-4">
		<Card.Root class="w-full max-w-lg">
			<Card.Header>
				<Card.Title><h1 class="text-lg">{title}</h1></Card.Title>
				{#if explanation}
					<Card.Description>{explanation}</Card.Description>
				{/if}
			</Card.Header>
			<Card.Content class="flex flex-col gap-3 text-sm">
				{#if session.state !== 'unreachable'}
					<p>{t.session.howTo}</p>
					<pre class="rounded-md bg-muted px-3 py-2 font-mono text-sm"><code>gcse open</code></pre>
					<p class="text-muted-foreground">{t.session.howToPrint}</p>
				{/if}
			</Card.Content>
			<Card.Footer>
				<Button variant="outline" onclick={() => session.start()}>{t.session.retry}</Button>
			</Card.Footer>
		</Card.Root>
	</main>
	<footer class="p-4 text-center text-xs text-muted-foreground">
		{t.app.license} ·
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- a file, not a view -->
		<a class="underline underline-offset-2" href="/third-party-notices.txt">{t.app.notices}</a>
	</footer>
</div>
