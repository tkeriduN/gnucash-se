<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Where a SIE file is chosen: with the button, or dropped anywhere on the
page. Several can be taken at once: the years of a company. Other files
are chosen with it too, when the page says which and with what words.
-->
<script lang="ts">
	import FileInputIcon from '@lucide/svelte/icons/file-input';
	import { Button } from '#lib/components/ui/button/index.js';
	import { droppedFiles } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Props = {
		onfiles: (files: File[]) => void;
		/** There is one already, and this would be another. */
		again?: boolean;
		disabled?: boolean;
		/** The kinds of file that the browser offers; those of SIE if none. */
		accept?: string;
		/** Whether several can be chosen at once. */
		multiple?: boolean;
		/** The words, when it is not SIE files that are chosen. */
		texts?: { choose: string; chooseOther: string; dropNow: string; dropHelp: string };
	};
	let {
		onfiles,
		again = false,
		disabled = false,
		accept = '.se,.si,.sie',
		multiple = true,
		texts
	}: Props = $props();

	const s = $derived(texts ?? i18n.t.sie);
	let chooser = $state<HTMLInputElement>();
	/* Entering a part of the page that is in another counts up before
	 * leaving the other counts down. */
	let depth = $state(0);

	const holdsFiles = (event: DragEvent) => event.dataTransfer?.types.includes('Files') ?? false;
	const closed = () =>
		disabled || document.querySelector('[role="dialog"], [role="alertdialog"]') !== null;

	function chosen(event: Event) {
		const input = event.currentTarget as HTMLInputElement;
		const files = [...(input.files ?? [])];
		// So that the same file can be chosen once more.
		input.value = '';
		if (files.length > 0) onfiles(files);
	}

	function dropped(event: DragEvent) {
		depth = 0;
		if (!holdsFiles(event) || !event.dataTransfer) return;
		// Otherwise the browser would leave the page and show the file.
		event.preventDefault();
		if (closed()) return;
		const files = droppedFiles(event.dataTransfer);
		if (files.length > 0) onfiles(multiple ? files : files.slice(0, 1));
	}
</script>

<svelte:window
	ondragenter={(event: DragEvent) => {
		if (holdsFiles(event)) ++depth;
	}}
	ondragleave={(event: DragEvent) => {
		if (holdsFiles(event) && depth > 0) --depth;
	}}
	ondragover={(event: DragEvent) => {
		if (!holdsFiles(event)) return;
		event.preventDefault();
		if (event.dataTransfer) event.dataTransfer.dropEffect = closed() ? 'none' : 'copy';
	}}
	ondrop={dropped}
/>

<div
	class="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-lg border border-dashed p-3 text-sm
		{depth > 0 ? 'border-primary bg-accent' : 'border-input'}"
	data-dropping={depth > 0 ? '' : undefined}
>
	<input bind:this={chooser} type="file" {accept} {multiple} hidden onchange={chosen} />
	<Button
		type="button"
		variant={again ? 'outline' : 'default'}
		{disabled}
		onclick={() => chooser?.click()}
	>
		<FileInputIcon aria-hidden="true" />
		{again ? s.chooseOther : s.choose}
	</Button>
	<p class="min-w-48 flex-1 text-xs text-muted-foreground">
		{depth > 0 ? s.dropNow : s.dropHelp}
	</p>
</div>
