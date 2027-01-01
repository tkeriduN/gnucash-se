<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import './layout.css';
	import { onMount } from 'svelte';
	import { page } from '$app/state';
	import EnrolTwoFactor from '#lib/components/app/enrol-two-factor.svelte';
	import SetPassword from '#lib/components/app/set-password.svelte';
	import SignIn from '#lib/components/app/sign-in.svelte';
	import { Toaster } from '#lib/components/ui/sonner/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import type { LayoutProps } from './$types';

	let { children }: LayoutProps = $props();

	/* The pages under /dev show the design system and need no books; the
	 * page to register at is for one who is nobody here yet. */
	const open = $derived(
		(page.route.id?.startsWith('/dev') ?? false) || page.route.id === '/register'
	);

	onMount(() => {
		void session.start();
	});
</script>

<a
	href="#main"
	class="sr-only z-50 rounded-md border bg-background px-3 py-2 text-sm focus:not-sr-only focus:fixed focus:top-2 focus:left-2"
>
	{i18n.t.app.skipToContent}
</a>

{#if open}
	{@render children()}
{:else if session.state === 'ready' && session.enrolmentRequired}
	<EnrolTwoFactor />
{:else if session.state === 'ready'}
	{@render children()}
{:else if session.state === 'starting'}
	<div class="flex min-h-svh items-center justify-center" role="status">
		<span class="text-sm text-muted-foreground">{i18n.t.app.loading}</span>
	</div>
{:else if session.state === 'choose-password' || session.state === 'link-invalid'}
	<SetPassword />
{:else}
	<SignIn />
{/if}

<Toaster position="bottom-right" containerAriaLabel={i18n.t.app.notifications} />
