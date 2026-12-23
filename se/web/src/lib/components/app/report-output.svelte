<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What a report becomes outside the screen: a PDF that the server sets, which
opens in a tab of its own, and a message with the PDF attached, for those
who may send mail from the company. Design 15, section 11.
-->
<script lang="ts">
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import SendIcon from '@lucide/svelte/icons/send';
	import { onDestroy } from 'svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Letter } from '#lib/invoices/letter.js';
	import { PdfOpener } from '#lib/reports/opener.svelte.js';
	import { pdfUrl } from '#lib/reports/pdf.js';
	import SendDialog from './send-dialog.svelte';

	let {
		companyId,
		address,
		title,
		period
	}: {
		companyId: string;
		/** The report as PDF below the company: src/lib/reports/pdf.ts. */
		address: string;
		/** The report's name, e.g. "Balansrapport". */
		title: string;
		/** The period it is of, as it is written in the message. */
		period: string;
	} = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.mail);
	/* Unknown until the server has said; then the button says why not. */
	const unavailable = $derived(company.server?.pdf === false);

	const pdf = new PdfOpener();
	onDestroy(() => pdf.dispose());

	// What of the dialog is used: typed here, as the linter does not see into .svelte files.
	let sender = $state<{ openWith: (letter: Letter) => void }>();
</script>

<div class="ml-auto flex flex-wrap items-center gap-2">
	<Button
		type="button"
		variant="outline"
		disabled={pdf.making || unavailable}
		aria-describedby={unavailable ? 'report-pdf-unavailable' : undefined}
		onclick={() => pdf.open(pdfUrl(companyId, address))}
	>
		<FileTextIcon aria-hidden="true" />
		{pdf.making ? m.pdfMaking : m.pdf}
	</Button>
	{#if company.can('mail.send')}
		<Button
			type="button"
			variant="outline"
			disabled={unavailable}
			onclick={() =>
				sender?.openWith({
					address,
					title: `${title}, ${period}`,
					to: '',
					subject: m.defaultSubject(title, period, company.info?.name ?? ''),
					text: m.defaultText(title, period)
				})}
		>
			<SendIcon aria-hidden="true" />
			{m.send}
		</Button>
	{/if}
</div>
{#if unavailable}
	<p id="report-pdf-unavailable" class="w-full text-xs text-muted-foreground">
		{m.pdfUnavailable}
	</p>
{/if}
{#if pdf.failure}
	<Alert.Root variant="destructive" class="w-full">
		<Alert.Description>{pdf.failure}</Alert.Description>
	</Alert.Root>
{/if}
{#if pdf.blocked}
	<p class="w-full text-sm" role="status">
		{m.pdfBlocked}
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- a file of the browser's own -->
		<a href={pdf.blocked} target="_blank" rel="noopener" class="font-medium underline">
			{m.pdfOpen}
		</a>
	</p>
{/if}

{#if company.can('mail.send')}
	<SendDialog bind:this={sender} {companyId} />
{/if}
