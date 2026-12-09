<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Something that the server gives once (a link to choose a password with, a
key to the API), to copy or to read off. It is in a field of its own so
that all of it can be selected, and is never put anywhere else by the
client.
-->
<script lang="ts">
	import CopyIcon from '@lucide/svelte/icons/copy';
	import { toast } from 'svelte-sonner';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let { id, label, value }: { id: string; label: string; value: string } = $props();

	const t = $derived(i18n.t);

	async function copy() {
		try {
			await navigator.clipboard.writeText(value);
			toast.success(t.desk.copied);
		} catch {
			// No clipboard to write to (an old browser, or not allowed): the
			// field is selected instead, for the user to copy.
			const field = document.getElementById(id);
			if (field instanceof HTMLInputElement) field.select();
		}
	}
</script>

<div class="flex flex-col gap-1.5">
	<Label for={id}>{label}</Label>
	<div class="flex gap-1">
		<Input
			{id}
			class="font-mono text-xs"
			readonly
			{value}
			autocomplete="off"
			spellcheck="false"
			onfocus={(event: FocusEvent & { currentTarget: HTMLInputElement }) =>
				event.currentTarget.select()}
		/>
		<Button type="button" variant="outline" class="gap-2" onclick={copy}>
			<CopyIcon aria-hidden="true" />
			{t.desk.copy}
		</Button>
	</div>
</div>
