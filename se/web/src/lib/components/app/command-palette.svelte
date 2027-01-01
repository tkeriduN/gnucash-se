<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The command palette: every view and action by name, from the keyboard.
-->
<script lang="ts">
	import KeyboardIcon from '@lucide/svelte/icons/keyboard';
	import LanguagesIcon from '@lucide/svelte/icons/languages';
	import LogOutIcon from '@lucide/svelte/icons/log-out';
	import MoonIcon from '@lucide/svelte/icons/moon';
	import SunIcon from '@lucide/svelte/icons/sun';
	import SunMoonIcon from '@lucide/svelte/icons/sun-moon';
	import { goto } from '$app/navigation';
	import * as Command from '#lib/components/ui/command/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import { theme } from '#lib/theme.svelte.js';
	import { groups, type Destination } from './nav.js';

	let {
		open = $bindable(false),
		destinations,
		onShortcuts
	}: { open?: boolean; destinations: Destination[]; onShortcuts: () => void } = $props();

	const t = $derived(i18n.t);

	function run(action: () => void | Promise<void>) {
		open = false;
		void action();
	}
</script>

<Command.Dialog bind:open title={t.palette.title} description={t.palette.description}>
	<Command.Input placeholder={t.palette.placeholder} />
	<Command.List>
		<Command.Empty>{t.palette.empty}</Command.Empty>
		{#each groups as group (group)}
			{@const inGroup = destinations.filter((destination) => destination.group === group)}
			{#if inGroup.length > 0}
				<Command.Group heading={group === 'start' ? t.palette.goTo : t.nav.groups[group]}>
					{#each inGroup as destination (destination.id)}
						{@const Icon = destination.icon}
						<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in nav.ts -->
						<Command.Item onSelect={() => run(() => goto(destination.href))}>
							<Icon aria-hidden="true" />
							<span>{destination.label(t)}</span>
						</Command.Item>
					{/each}
				</Command.Group>
			{/if}
		{/each}
		<Command.Separator />
		<Command.Group heading={t.palette.actions}>
			<Command.Item onSelect={() => run(() => theme.set('light'))}>
				<SunIcon aria-hidden="true" />
				<span>{t.theme.label}: {t.theme.light}</span>
			</Command.Item>
			<Command.Item onSelect={() => run(() => theme.set('dark'))}>
				<MoonIcon aria-hidden="true" />
				<span>{t.theme.label}: {t.theme.dark}</span>
			</Command.Item>
			<Command.Item onSelect={() => run(() => theme.set('system'))}>
				<SunMoonIcon aria-hidden="true" />
				<span>{t.theme.label}: {t.theme.system}</span>
			</Command.Item>
			<Command.Item onSelect={() => run(() => i18n.set(i18n.language === 'sv' ? 'en' : 'sv'))}>
				<LanguagesIcon aria-hidden="true" />
				<span>{t.language.label}: {i18n.language === 'sv' ? t.language.en : t.language.sv}</span>
			</Command.Item>
			<Command.Item onSelect={() => run(onShortcuts)}>
				<KeyboardIcon aria-hidden="true" />
				<span>{t.palette.shortcuts}</span>
				<Command.Shortcut>Ctrl /</Command.Shortcut>
			</Command.Item>
			{#if session.canSignOut}
				<Command.Item onSelect={() => run(() => session.signOut())}>
					<LogOutIcon aria-hidden="true" />
					<span>{t.session.signOut}</span>
				</Command.Item>
			{/if}
		</Command.Group>
	</Command.List>
</Command.Dialog>
