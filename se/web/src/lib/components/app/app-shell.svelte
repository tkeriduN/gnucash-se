<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The frame around every view of a company: the sidebar with the views, the
header with search, and who is logged in.
-->
<script lang="ts">
	import ChevronsUpDownIcon from '@lucide/svelte/icons/chevrons-up-down';
	import ExternalLinkIcon from '@lucide/svelte/icons/external-link';
	import LayoutGridIcon from '@lucide/svelte/icons/layout-grid';
	import LogOutIcon from '@lucide/svelte/icons/log-out';
	import SearchIcon from '@lucide/svelte/icons/search';
	import UserIcon from '@lucide/svelte/icons/user';
	import type { Snippet } from 'svelte';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { Kbd } from '#lib/components/ui/kbd/index.js';
	import * as Sidebar from '#lib/components/ui/sidebar/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { startWindow } from '#lib/local/windows.js';
	import { session } from '#lib/session.svelte.js';
	import CommandPalette from './command-palette.svelte';
	import { deskPages } from './desk-nav.js';
	import LiveStatus from './live-status.svelte';
	import { destinations as allDestinations, groups } from './nav.js';
	import PreferencesMenu from './preferences-menu.svelte';
	import ShortcutsDialog from './shortcuts-dialog.svelte';

	let { companyId, children }: { companyId: string; children: Snippet } = $props();

	const t = $derived(i18n.t);
	/* On a person's own machine there is one user: nobody to give a role. */
	const destinations = $derived(
		allDestinations(companyId).filter(
			(destination) =>
				(!destination.permission || company.can(destination.permission)) &&
				!(session.local && destination.id === 'members')
		)
	);
	/* The view that is shown: the longest address that the page's begins with. */
	const current = $derived(
		destinations
			.filter(
				(destination) =>
					page.url.pathname === destination.href ||
					page.url.pathname.startsWith(destination.href + '/')
			)
			.sort((a, b) => b.href.length - a.href.length)[0]?.id
	);

	/* The user's own account, and what an administrator of the organisation
	 * sees to: pages of the gateway's, outside the companies. */
	const desk = $derived(
		session.way === 'password'
			? deskPages().filter(
					(one) => one.id !== 'companies' && (!one.permission || session.can(one.permission))
				)
			: []
	);

	let sidebarOpen = $state(readSidebar());
	let paletteOpen = $state(false);
	let shortcutsOpen = $state(false);

	function readSidebar(): boolean {
		try {
			return localStorage.getItem('gcse-sidebar') !== 'false';
		} catch {
			return true;
		}
	}

	function onkeydown(event: KeyboardEvent) {
		if (!(event.ctrlKey || event.metaKey) || event.altKey) return;
		if (event.key === 'k') {
			event.preventDefault();
			paletteOpen = !paletteOpen;
		} else if (event.key === '/') {
			event.preventDefault();
			shortcutsOpen = !shortcutsOpen;
		}
	}
</script>

<svelte:window {onkeydown} />

<Sidebar.Provider bind:open={sidebarOpen}>
	<Sidebar.Root collapsible="icon">
		<Sidebar.Header>
			{#if company.reachable.length > 1 && !session.local}
				<!-- Behind the gateway a user may have several companies: from
				     one to another, or to the list of them all. On a person's own
				     machine a company has its window, and the way to another is
				     the list of them in its own. -->
				<DropdownMenu.Root>
					<DropdownMenu.Trigger>
						{#snippet child({ props })}
							<button
								{...props}
								type="button"
								class="flex w-full items-center gap-2 rounded-md px-2 py-1 text-left outline-none group-data-[collapsible=icon]:hidden hover:bg-sidebar-accent focus-visible:ring-2 focus-visible:ring-sidebar-ring"
							>
								<span class="flex min-w-0 flex-1 flex-col gap-0.5">
									<span class="text-xs text-muted-foreground">
										<span class="sr-only">{t.session.switchCompany}:</span>
										{t.app.name}
									</span>
									<span class="truncate text-sm font-semibold">
										{company.info?.name ?? t.app.loading}
									</span>
								</span>
								<ChevronsUpDownIcon
									class="size-4 shrink-0 text-muted-foreground"
									aria-hidden="true"
								/>
							</button>
						{/snippet}
					</DropdownMenu.Trigger>
					<DropdownMenu.Content align="start" class="w-64">
						<DropdownMenu.Group>
							<DropdownMenu.Label>{t.session.switchCompany}</DropdownMenu.Label>
							{#each company.reachable as one (one.id)}
								<DropdownMenu.Item>
									{#snippet child({ props })}
										<a
											{...props}
											href={resolve('/c/[company]', { company: one.id })}
											aria-current={one.id === companyId ? 'true' : undefined}
										>
											<span class="min-w-0 flex-1 truncate">{one.name}</span>
											{#if one.role}
												<span class="text-xs text-muted-foreground">
													{t.session.roles[one.role]}
												</span>
											{/if}
										</a>
									{/snippet}
								</DropdownMenu.Item>
							{/each}
						</DropdownMenu.Group>
						<DropdownMenu.Separator />
						<DropdownMenu.Item>
							{#snippet child({ props })}
								<a {...props} href="{resolve('/(desk)')}?list">{t.session.allCompanies}</a>
							{/snippet}
						</DropdownMenu.Item>
					</DropdownMenu.Content>
				</DropdownMenu.Root>
			{:else}
				<div class="flex flex-col gap-0.5 px-2 py-1 group-data-[collapsible=icon]:hidden">
					<span class="text-xs text-muted-foreground">{t.app.name}</span>
					<span class="truncate text-sm font-semibold">{company.info?.name ?? t.app.loading}</span>
				</div>
			{/if}
		</Sidebar.Header>
		<Sidebar.Content>
			<nav aria-label={t.nav.main}>
				{#each groups as group (group)}
					{@const inGroup = destinations.filter((destination) => destination.group === group)}
					{#if inGroup.length > 0}
						<Sidebar.Group class="py-1">
							{#if group !== 'start'}
								<Sidebar.GroupLabel id="nav-group-{group}">
									{t.nav.groups[group]}
								</Sidebar.GroupLabel>
							{/if}
							<Sidebar.GroupContent>
								<Sidebar.Menu
									aria-labelledby={group === 'start' ? undefined : `nav-group-${group}`}
								>
									{#each inGroup as destination (destination.id)}
										{@const Icon = destination.icon}
										<Sidebar.MenuItem>
											<Sidebar.MenuButton
												isActive={current === destination.id}
												tooltipContent={destination.label(t)}
											>
												{#snippet child({ props })}
													<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved in nav.ts -->
													<a
														href={destination.href}
														{...props}
														aria-current={current === destination.id ? 'page' : undefined}
													>
														<Icon aria-hidden="true" />
														<span>{destination.label(t)}</span>
													</a>
													<!-- eslint-enable svelte/no-navigation-without-resolve -->
												{/snippet}
											</Sidebar.MenuButton>
										</Sidebar.MenuItem>
									{/each}
								</Sidebar.Menu>
							</Sidebar.GroupContent>
						</Sidebar.Group>
					{/if}
				{/each}
			</nav>
		</Sidebar.Content>
		<Sidebar.Footer>
			{#if company.server}
				<!-- Whoever uses the program over a network is offered its source
				     (AGPL, section 13). -->
				<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- another site -->
				<a
					class="flex items-center gap-1.5 px-2 py-1 text-xs text-muted-foreground group-data-[collapsible=icon]:hidden hover:text-foreground"
					href={company.server.source}
					rel="noreferrer external"
				>
					<ExternalLinkIcon class="size-3" aria-hidden="true" />
					{t.app.source} · {company.server.version}
				</a>
			{/if}
			<!-- eslint-disable svelte/no-navigation-without-resolve -- a file, not a view -->
			<a
				class="px-2 pb-1 text-xs text-muted-foreground group-data-[collapsible=icon]:hidden hover:text-foreground"
				href="/third-party-notices.txt"
			>
				{t.app.notices}
			</a>
			<!-- eslint-enable svelte/no-navigation-without-resolve -->
		</Sidebar.Footer>
		<Sidebar.Rail />
	</Sidebar.Root>
	<Sidebar.Inset class="min-w-0">
		<header
			class="sticky top-0 z-10 flex h-12 shrink-0 items-center gap-2 border-b bg-background/95 px-3"
		>
			<Sidebar.Trigger />
			<Button
				variant="outline"
				size="sm"
				class="w-64 justify-start gap-2 text-muted-foreground max-sm:w-auto"
				onclick={() => (paletteOpen = true)}
			>
				<SearchIcon aria-hidden="true" />
				<span class="max-sm:sr-only">{t.palette.open}</span>
				<Kbd class="ml-auto max-sm:hidden">Ctrl K</Kbd>
			</Button>
			<div class="ml-auto flex items-center gap-1">
				<LiveStatus {companyId} />
				<PreferencesMenu />
				{#if session.local}
					<Button
						variant="ghost"
						size="sm"
						class="gap-2"
						href={resolve('/(desk)')}
						target={startWindow}
					>
						<LayoutGridIcon aria-hidden="true" />
						<span class="max-sm:sr-only">{t.local.allCompanies}</span>
					</Button>
				{:else}
					<DropdownMenu.Root>
						<DropdownMenu.Trigger>
							{#snippet child({ props })}
								<Button {...props} variant="ghost" size="sm" class="gap-2">
									<UserIcon aria-hidden="true" />
									<span class="max-sm:sr-only">{session.user}</span>
								</Button>
							{/snippet}
						</DropdownMenu.Trigger>
						<DropdownMenu.Content align="end" class="w-56">
							<DropdownMenu.Group>
								<DropdownMenu.Label>
									<span class="block text-xs font-normal text-muted-foreground">
										{t.session.signedInAs}
									</span>
									{session.user}{company.access?.role
										? ` · ${t.session.roles[company.access.role]}`
										: ''}
								</DropdownMenu.Label>
							</DropdownMenu.Group>
							{#if desk.length > 0}
								<DropdownMenu.Separator />
								<DropdownMenu.Group>
									{#each desk as one (one.id)}
										<DropdownMenu.Item>
											{#snippet child({ props })}
												<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in desk-nav.ts -->
												<a {...props} href={one.href}>{one.label(t)}</a>
											{/snippet}
										</DropdownMenu.Item>
									{/each}
								</DropdownMenu.Group>
							{/if}
							{#if session.canSignOut}
								<DropdownMenu.Separator />
								<DropdownMenu.Item onSelect={() => session.signOut()}>
									<LogOutIcon aria-hidden="true" />
									{t.session.signOut}
								</DropdownMenu.Item>
							{/if}
						</DropdownMenu.Content>
					</DropdownMenu.Root>
				{/if}
			</div>
		</header>
		<main id="main" tabindex="-1" class="flex-1 p-4 outline-none md:p-6">
			{@render children()}
		</main>
	</Sidebar.Inset>
</Sidebar.Provider>

<CommandPalette bind:open={paletteOpen} {destinations} onShortcuts={() => (shortcutsOpen = true)} />
<ShortcutsDialog bind:open={shortcutsOpen} />
