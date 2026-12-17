<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A supporting document to look at. Pictures and PDF files are shown by the
browser itself; the rest can be saved. The server gives every file a policy
of its own under which nothing in it can load or run anything.
-->
<script lang="ts">
	import DownloadIcon from '@lucide/svelte/icons/download';
	import ExternalLinkIcon from '@lucide/svelte/icons/external-link';
	import { contentAddress, showingOf } from '#lib/documents/files.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Props = {
		companyId: string;
		document: { id: string; name: string; kind: string };
	};
	let { companyId, document }: Props = $props();

	const d = $derived(i18n.t.documents);
	const address = $derived(contentAddress(companyId, document.id));
	const showing = $derived(showingOf(document.kind));
	/* Browsers on phones show no PDF file inside a page. */
	const pdfHere = navigator.pdfViewerEnabled !== false;

	/* The address whose picture did not come. */
	let broken = $state('');
</script>

<figure class="flex min-w-0 flex-col gap-2" aria-label={d.showing(document.name)}>
	{#if showing === 'picture' && broken !== address}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="max-h-[75vh] overflow-auto rounded-lg border bg-muted"
			role="region"
			aria-label={document.name}
			tabindex="0"
		>
			<img
				class="mx-auto h-auto max-w-full"
				src={address}
				alt={document.name}
				onerror={() => (broken = address)}
			/>
		</div>
	{:else if showing === 'pdf' && pdfHere}
		<iframe
			class="h-[75vh] w-full rounded-lg border bg-muted"
			src="{address}#navpanes=0&view=FitH"
			title={document.name}
		></iframe>
	{:else}
		<p class="rounded-lg border bg-muted p-4 text-sm text-muted-foreground">
			{broken === address ? d.broken : showing === 'pdf' ? d.pdfElsewhere : d.notShown}
		</p>
	{/if}
	<figcaption class="flex flex-wrap items-center gap-2">
		{#if showing !== 'none'}
			<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- not a page of the client -->
			<Button variant="outline" size="sm" href={address} target="_blank" rel="noopener">
				<ExternalLinkIcon aria-hidden="true" />
				{d.openAlone}
			</Button>
		{/if}
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- not a page of the client -->
		<Button
			variant="outline"
			size="sm"
			href={contentAddress(companyId, document.id, true)}
			download={document.name}
		>
			<DownloadIcon aria-hidden="true" />
			{d.save}
		</Button>
	</figcaption>
</figure>
