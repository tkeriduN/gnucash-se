<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The supporting documents of a voucher: what there is, the one that is
looked at, and where more are added. Used on a voucher that exists, on one
that is being written and in the inbox; what can be done with each document
is up to the page.
-->
<script lang="ts">
	import FileIcon from '@lucide/svelte/icons/file';
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import ImageIcon from '@lucide/svelte/icons/image';
	import RotateCcwIcon from '@lucide/svelte/icons/rotate-ccw';
	import XIcon from '@lucide/svelte/icons/x';
	import type { Snippet } from 'svelte';
	import { resolve } from '$app/paths';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import { formatSize, kindName, showingOf, type Listed } from '#lib/documents/files.js';
	import type { SameFile } from '#lib/documents/same-file.js';
	import type { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import DocumentAdder from './document-adder.svelte';
	import DocumentViewer from './document-viewer.svelte';

	type Props = {
		companyId: string;
		documents: readonly Listed[];
		/** What is being sent, if documents may be added. */
		uploads?: Uploads;
		/** Where the very same file is already, by the document's id. */
		same?: Readonly<Record<string, readonly SameFile[]>>;
		/** The id of the one that is shown; "" for none. */
		selected?: string;
		/** What can be done with a document: buttons after its name. */
		actions?: Snippet<[Listed]>;
		/** More about a document, below its name. */
		about?: Snippet<[Listed]>;
		/** What is between the adding and the list. */
		filter?: Snippet;
		/** After the list: to read more of it. */
		more?: Snippet;
		/** The heading, if not "Supporting documents"; "" for none. */
		heading?: string;
		/** What to say when there are none. */
		empty?: string;
	};
	let {
		companyId,
		documents,
		uploads,
		same = {},
		selected = $bindable(''),
		actions,
		about,
		filter,
		more,
		heading,
		empty
	}: Props = $props();

	const d = $derived(i18n.t.documents);
	const shown = $derived(documents.find((one) => one.id === selected));
	const underWay = $derived(uploads ? [...uploads.under] : []);

	/* Read out when a file has arrived or failed, not at every step. */
	const announced = $derived(
		underWay.some((one) => one.state === 'failed')
			? ''
			: underWay.length > 0
				? d.sendingCount(underWay.length)
				: ''
	);

	const iconOf = (kind: string) =>
		showingOf(kind) === 'picture' ? ImageIcon : showingOf(kind) === 'pdf' ? FileTextIcon : FileIcon;

	$effect(() => {
		void company.aboutServer();
	});
</script>

<svelte:window
	onbeforeunload={(event: BeforeUnloadEvent) => {
		// What is being sent is lost when the browser leaves the client.
		if (uploads?.busy) event.preventDefault();
	}}
/>

<section class="flex min-w-0 flex-col gap-3" aria-labelledby="documents-heading">
	<h2 id="documents-heading" class={heading === '' ? 'sr-only' : 'text-base font-semibold'}>
		{heading || d.title}
		{#if documents.length > 0 && heading === undefined}
			<span class="font-normal text-muted-foreground">({documents.length})</span>
		{/if}
	</h2>

	{#if uploads}
		<DocumentAdder
			limit={company.server?.max_document_size}
			onfiles={(files: File[]) => uploads.add(files)}
		/>
	{/if}
	{@render filter?.()}
	{#if documents.length === 0 && (empty || !uploads)}
		<p class="text-sm text-muted-foreground">{empty ?? d.none}</p>
	{/if}

	{#if documents.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<ul
			class="flex flex-col gap-1 {documents.length > 8 ? 'max-h-80 overflow-y-auto' : ''}"
			aria-labelledby="documents-heading"
			tabindex={documents.length > 8 ? 0 : undefined}
		>
			{#each documents as one (one.id)}
				{@const Icon = iconOf(one.kind)}
				<li class="rounded-lg border {one.id === selected ? 'border-primary' : ''}">
					<div class="flex flex-wrap items-center gap-1 p-1">
						<button
							type="button"
							class="flex min-w-40 flex-1 items-center gap-2 rounded-md px-2 py-1.5 text-left text-sm outline-none
								hover:bg-muted focus-visible:ring-3 focus-visible:ring-ring/50"
							aria-pressed={one.id === selected}
							onclick={() => (selected = one.id === selected ? '' : one.id)}
						>
							<Icon class="size-4 shrink-0 text-muted-foreground" aria-hidden="true" />
							<span class="min-w-0 break-words {one.struck ? 'line-through' : ''}">{one.name}</span>
							<span class="ml-auto shrink-0 text-xs text-muted-foreground">
								{kindName(one.kind, one.name)}
								{formatSize(one.size, i18n.language)}
							</span>
						</button>
						{@render actions?.(one)}
					</div>
					{@render about?.(one)}
					{#if one.struck}
						<p class="px-3 pb-2 text-xs text-muted-foreground">
							<span class="font-medium text-destructive">{d.struck}</span>
							{d.struckBy(one.struck_at ? localMoment(one.struck_at) : '', one.struck_by ?? '')}
							{one.reason ?? ''}
						</p>
					{/if}
					{#if same[one.id]?.length}
						<p class="flex flex-wrap items-center gap-x-2 px-3 pb-2 text-xs">
							<span class="font-medium text-warning">{d.sameFile}</span>
							{#each same[one.id] as other (other.document + (other.voucher ?? ''))}
								{#if other.voucher}
									<a
										class="inline-flex min-h-6 items-center text-primary underline underline-offset-4"
										href={resolve('/c/[company]/vouchers/[voucher]', {
											company: companyId,
											voucher: other.voucher
										})}
									>
										{other.label}
									</a>
								{:else}
									<span>{d.sameInInbox(other.label)}</span>
								{/if}
							{/each}
						</p>
					{/if}
				</li>
			{/each}
		</ul>
		{@render more?.()}
	{/if}

	{#if underWay.length > 0}
		<ul class="flex flex-col gap-1" aria-label={d.sending}>
			{#each underWay as one (one.key)}
				<li class="flex flex-wrap items-center gap-2 rounded-lg border p-2 text-sm">
					<span class="min-w-40 flex-1 break-words">{one.file.name}</span>
					{#if one.state === 'failed'}
						<span class="w-full text-xs text-destructive sm:w-auto" role="alert">
							{one.failure}
						</span>
						{#if one.again}
							<Button
								type="button"
								variant="outline"
								size="sm"
								onclick={() => uploads?.retry(one)}
								aria-label="{d.retry} {one.file.name}"
							>
								<RotateCcwIcon aria-hidden="true" />
								{d.retry}
							</Button>
						{/if}
					{:else}
						<progress
							class="h-2 w-32 accent-primary"
							max="1"
							value={one.state === 'sending' ? one.sent : 0}
							aria-label={d.progressOf(one.file.name)}
						></progress>
					{/if}
					<Button
						type="button"
						variant="ghost"
						size="icon-sm"
						onclick={() => uploads?.remove(one)}
						aria-label={d.giveUp(one.file.name)}
					>
						<XIcon aria-hidden="true" />
					</Button>
				</li>
			{/each}
		</ul>
	{/if}
	<p class="sr-only" role="status">{announced}</p>

	{#if shown}
		<DocumentViewer {companyId} document={shown} />
	{/if}
</section>
