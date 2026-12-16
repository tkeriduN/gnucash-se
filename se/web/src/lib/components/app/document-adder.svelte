<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Where supporting documents are added: files are dropped anywhere on the
page, pasted, chosen with a button, or on a phone photographed. The button
does all that the mouse can do.
-->
<script lang="ts">
	import CameraIcon from '@lucide/svelte/icons/camera';
	import UploadIcon from '@lucide/svelte/icons/upload';
	import { Button } from '#lib/components/ui/button/index.js';
	import { localMoment } from '#lib/dates.js';
	import { droppedFiles, formatSize, pastedFiles } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Props = {
		onfiles: (files: File[]) => void;
		/** The most that a file may be, in bytes, if it is known. */
		limit?: number;
	};
	let { onfiles, limit }: Props = $props();

	const d = $derived(i18n.t.documents);

	let chooser = $state<HTMLInputElement>();
	let camera = $state<HTMLInputElement>();
	/* Entering a part of the page that is in another counts up before
	 * leaving the other counts down. */
	let depth = $state(0);

	const holdsFiles = (event: DragEvent) => event.dataTransfer?.types.includes('Files') ?? false;
	/* What is under a dialog is not to be reached, with files either. */
	const covered = () => document.querySelector('[role="dialog"], [role="alertdialog"]') !== null;

	function give(files: File[]) {
		if (files.length > 0) onfiles(files);
	}

	function chosen(event: Event) {
		const input = event.currentTarget as HTMLInputElement;
		give([...(input.files ?? [])]);
		// So that the same file can be chosen once more.
		input.value = '';
	}

	function dropped(event: DragEvent) {
		depth = 0;
		if (!holdsFiles(event) || !event.dataTransfer) return;
		// Otherwise the browser would leave the page and show the file.
		event.preventDefault();
		if (!covered()) give(droppedFiles(event.dataTransfer));
	}

	function pasted(event: ClipboardEvent) {
		if (!event.clipboardData || covered()) return;
		const moment = localMoment(new Date().toISOString()).replace(':', '.');
		const files = pastedFiles(event.clipboardData, (ending) => d.pastedName(moment, ending));
		if (files.length === 0) return;
		event.preventDefault();
		give(files);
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
		if (event.dataTransfer) event.dataTransfer.dropEffect = covered() ? 'none' : 'copy';
	}}
	ondrop={dropped}
	onpaste={pasted}
/>

<div
	class="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-lg border border-dashed p-3 text-sm
		{depth > 0 ? 'border-primary bg-accent' : 'border-input'}"
	data-dropping={depth > 0 ? '' : undefined}
>
	<input bind:this={chooser} type="file" multiple hidden onchange={chosen} />
	<input
		bind:this={camera}
		type="file"
		accept="image/*"
		capture="environment"
		hidden
		onchange={chosen}
	/>
	<Button type="button" variant="outline" onclick={() => chooser?.click()}>
		<UploadIcon aria-hidden="true" />
		{d.choose}
	</Button>
	<Button
		type="button"
		variant="outline"
		class="hidden pointer-coarse:inline-flex"
		onclick={() => camera?.click()}
	>
		<CameraIcon aria-hidden="true" />
		{d.photograph}
	</Button>
	<p class="min-w-48 flex-1 text-xs text-muted-foreground">
		{depth > 0 ? d.dropNow : d.dropHelp}
		{#if limit && depth === 0}{d.atMost(formatSize(limit, i18n.language))}{/if}
	</p>
</div>
