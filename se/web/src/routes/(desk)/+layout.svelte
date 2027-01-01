<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The frame around the pages that belong to no company: the user's own
account, and what an administrator of the organisation sees to.
-->
<script lang="ts">
	import LogOutIcon from '@lucide/svelte/icons/log-out';
	import { page } from '$app/state';
	import { deskPages } from '#lib/components/app/desk-nav.js';
	import PreferencesMenu from '#lib/components/app/preferences-menu.svelte';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import type { LayoutProps } from './$types';

	let { children }: LayoutProps = $props();

	const t = $derived(i18n.t);
	/* The pages are the gateway's: a book host that is run on its own has
	 * one user and one company, and nothing here to go to. */
	const pages = $derived(
		session.way === 'password'
			? deskPages().filter((one) => !one.permission || session.can(one.permission))
			: []
	);
	const current = $derived(
		pages
			.filter(
				(one) => page.url.pathname === one.href || page.url.pathname.startsWith(one.href + '/')
			)
			.sort((a, b) => b.href.length - a.href.length)[0]?.id
	);
</script>

<div class="flex min-h-svh flex-col">
	<header class="border-b bg-muted/40">
		<div class="mx-auto flex max-w-5xl flex-wrap items-center gap-x-4 gap-y-1 px-4 py-2">
			<span class="text-sm font-semibold">{t.app.name}</span>
			<nav aria-label={t.desk.nav} class="flex flex-1 flex-wrap items-center gap-1">
				{#each pages as one (one.id)}
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in desk-nav.ts -->
					<a
						href={one.href}
						aria-current={current === one.id ? 'page' : undefined}
						class="rounded-md px-2.5 py-1.5 text-sm outline-none hover:bg-accent focus-visible:ring-3 focus-visible:ring-ring/50 aria-[current=page]:bg-accent aria-[current=page]:font-medium"
					>
						{one.label(t)}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				{/each}
			</nav>
			<div class="flex items-center gap-1">
				<PreferencesMenu />
				{#if session.canSignOut}
					<Button variant="ghost" size="sm" class="gap-2" onclick={() => session.signOut()}>
						<LogOutIcon aria-hidden="true" />
						<span class="max-sm:sr-only">{t.session.signOut}</span>
					</Button>
				{/if}
			</div>
		</div>
	</header>
	<main id="main" tabindex="-1" class="mx-auto w-full max-w-5xl flex-1 p-4 outline-none md:p-6">
		{@render children()}
	</main>
</div>
