<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The frame around the pages that belong to no company: the user's own
account, and what an administrator of the organisation sees to. One who
is in several organisations chooses here which one that is; the pages are
made anew when another is chosen.
-->
<script lang="ts">
	import LogOutIcon from '@lucide/svelte/icons/log-out';
	import { toast } from 'svelte-sonner';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { describeFailure } from '#lib/api/errors.js';
	import { deskPages } from '#lib/components/app/desk-nav.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import PreferencesMenu from '#lib/components/app/preferences-menu.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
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

	const o = $derived(t.organisations);
	const chosen = $derived(session.organisation?.short_name ?? '');
	const invitations = $derived(session.invitations);
	const shut = $derived(session.memberships.find((one) => one.current && one.suspended));
	const onAccount = $derived(page.url.pathname.startsWith(resolve('/(desk)/account')));
	let switching = $state(false);

	/* Another organisation: the session is as that one sees the user, and
	 * a page that the user may not see there gives way to the start. */
	async function choose(event: Event) {
		const wanted = (event.currentTarget as HTMLSelectElement).value;
		if (switching || wanted === chosen) return;
		switching = true;
		try {
			await session.chooseOrganisation(wanted);
			const allowed = deskPages().some(
				(one) =>
					(!one.permission || session.can(one.permission)) &&
					(page.url.pathname === one.href || page.url.pathname.startsWith(one.href + '/'))
			);
			// eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved, with a query
			if (!allowed) await goto(`${resolve('/(desk)')}?list`);
		} catch (error) {
			toast.error(describeFailure(error).message);
			await session.readOrganisations();
		} finally {
			switching = false;
		}
	}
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
				{#if session.memberships.length > 1}
					<label class="sr-only" for="desk-organisation">{o.choose}</label>
					<NativeSelect
						id="desk-organisation"
						name="desk-organisation"
						class="h-8 max-w-48 text-sm"
						value={chosen}
						disabled={switching}
						onchange={choose}
					>
						{#each session.memberships as one (one.id)}
							<option value={one.short_name}>{one.name}</option>
						{/each}
					</NativeSelect>
				{/if}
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
		{#if shut}
			<Alert.Root class="mb-6" variant="destructive" role="alert">
				<Alert.Description>{o.shutBanner(shut.name)}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if invitations.length > 0 && !onAccount}
			<Alert.Root class="mb-6" role="status" data-testid="invitations">
				<Alert.Title>
					{invitations.length === 1
						? o.invited(invitations[0].name)
						: o.invitedMany(invitations.length)}
				</Alert.Title>
				<Alert.Description>
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a fragment -->
					<a
						class="underline underline-offset-2"
						href={`${resolve('/(desk)/account')}#account-organisations`}
					>
						{o.answer}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				</Alert.Description>
			</Alert.Root>
		{/if}
		{#key session.organisation?.id}
			{@render children()}
		{/key}
	</main>
</div>
