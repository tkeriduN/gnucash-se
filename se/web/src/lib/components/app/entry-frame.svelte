<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The frame around what is shown outside a company: signing in, choosing a
password, choosing a company. The form comes first on the page, so that a
keyboard on the screen does not cover its button.
-->
<script lang="ts">
	import type { Snippet } from 'svelte';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import PreferencesMenu from './preferences-menu.svelte';

	let { title, actions, children }: { title: string; actions?: Snippet; children: Snippet } =
		$props();

	const t = $derived(i18n.t);
</script>

<svelte:head><title>{title} – {t.app.name}</title></svelte:head>

<div class="flex min-h-svh flex-col bg-muted/40">
	<header class="flex items-center justify-between gap-2 p-4">
		<span class="text-sm font-semibold">{t.app.name}</span>
		<div class="flex items-center gap-1">
			<PreferencesMenu />
			{@render actions?.()}
		</div>
	</header>
	<main id="main" class="flex flex-1 items-start justify-center p-4 sm:items-center">
		{@render children()}
	</main>
	<footer class="p-4 text-center text-xs text-muted-foreground">
		{t.app.license} ·
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- a file, not a view -->
		<a class="underline underline-offset-2" href="/third-party-notices.txt">{t.app.notices}</a>
	</footer>
</div>
