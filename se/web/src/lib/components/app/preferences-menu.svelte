<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Theme and language: what holds for this browser, not for the books.
-->
<script lang="ts">
	import SunMoonIcon from '@lucide/svelte/icons/sun-moon';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { i18n, languages, type Language } from '#lib/i18n/index.svelte.js';
	import { theme, type Scheme } from '#lib/theme.svelte.js';

	const t = $derived(i18n.t);
</script>

<DropdownMenu.Root>
	<DropdownMenu.Trigger>
		{#snippet child({ props })}
			<Button {...props} variant="ghost" size="icon" aria-label={t.theme.label}>
				<SunMoonIcon aria-hidden="true" />
			</Button>
		{/snippet}
	</DropdownMenu.Trigger>
	<DropdownMenu.Content align="end" class="w-72">
		<DropdownMenu.Group>
			<DropdownMenu.Label>{t.theme.label}</DropdownMenu.Label>
			<DropdownMenu.RadioGroup
				value={theme.scheme}
				onValueChange={(value) => theme.set(value as Scheme)}
			>
				<DropdownMenu.RadioItem value="system">
					{t.theme.systemNow(theme.system === 'dark' ? t.theme.dark : t.theme.light)}
				</DropdownMenu.RadioItem>
				<DropdownMenu.RadioItem value="light">{t.theme.light}</DropdownMenu.RadioItem>
				<DropdownMenu.RadioItem value="dark">{t.theme.dark}</DropdownMenu.RadioItem>
			</DropdownMenu.RadioGroup>
		</DropdownMenu.Group>
		<DropdownMenu.Separator />
		<DropdownMenu.Group>
			<DropdownMenu.Label>{t.language.label}</DropdownMenu.Label>
			<DropdownMenu.RadioGroup
				value={i18n.language}
				onValueChange={(value) => i18n.set(value as Language)}
			>
				{#each languages as language (language)}
					<DropdownMenu.RadioItem value={language} lang={language}>
						{t.language[language]}
					</DropdownMenu.RadioItem>
				{/each}
			</DropdownMenu.RadioGroup>
		</DropdownMenu.Group>
	</DropdownMenu.Content>
</DropdownMenu.Root>
