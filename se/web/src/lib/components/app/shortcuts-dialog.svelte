<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The keys that work everywhere. No shortcut is a letter on its own: such a
key would fire while someone types or speaks to the computer.
-->
<script lang="ts">
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Kbd, KbdGroup } from '#lib/components/ui/kbd/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let { open = $bindable(false) }: { open?: boolean } = $props();

	const t = $derived(i18n.t);
	const rows = $derived([
		{ keys: ['Ctrl', 'K'], what: t.shortcuts.openPalette },
		{ keys: ['Ctrl', 'B'], what: t.shortcuts.toggleSidebar },
		{ keys: ['Ctrl', '/'], what: t.shortcuts.showShortcuts },
		{ keys: ['Tab'], what: t.shortcuts.nextField },
		{ keys: ['Shift', 'Tab'], what: t.shortcuts.previousField },
		{ keys: ['Esc'], what: t.shortcuts.closeDialog }
	]);
	/* When a voucher is written. */
	const voucherRows = $derived([
		{ keys: ['Enter'], what: t.shortcuts.nextFieldEnter },
		{ keys: ['Ctrl', 'Enter'], what: t.shortcuts.saveVoucher },
		{ keys: ['\u2191', '\u2193'], what: t.shortcuts.rowUpDown },
		{ keys: ['='], what: t.shortcuts.fillRest },
		{ keys: ['Alt', '\u2193'], what: t.shortcuts.openAccounts },
		{ keys: ['Alt', 'Insert'], what: t.shortcuts.newLine },
		{ keys: ['Ctrl', 'Delete'], what: t.shortcuts.removeLine }
	]);
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{t.shortcuts.title}</Dialog.Title>
			<Dialog.Description>{t.shortcuts.description}</Dialog.Description>
		</Dialog.Header>
		<dl class="grid grid-cols-[auto_1fr] items-center gap-x-4 gap-y-2 text-sm">
			{#each rows as row (row.what)}
				<dt>
					<KbdGroup>
						{#each row.keys as key (key)}<Kbd>{key}</Kbd>{/each}
					</KbdGroup>
				</dt>
				<dd>{row.what}</dd>
			{/each}
		</dl>
		<h3 class="text-sm font-semibold">{t.nav.newVoucher}</h3>
		<dl class="grid grid-cols-[auto_1fr] items-center gap-x-4 gap-y-2 text-sm">
			{#each voucherRows as row (row.what)}
				<dt>
					<KbdGroup>
						{#each row.keys as key (key)}<Kbd>{key}</Kbd>{/each}
					</KbdGroup>
				</dt>
				<dd>{row.what}</dd>
			{/each}
		</dl>
	</Dialog.Content>
</Dialog.Root>
