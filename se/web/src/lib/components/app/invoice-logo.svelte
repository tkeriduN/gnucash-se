<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The logotype on the invoices: shown, chosen and taken away. It is saved
by itself, as soon as it is chosen.
-->
<script lang="ts">
	import { toast } from 'svelte-sonner';
	import { api, ApiError, csrfHeader, refusal, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let {
		companyId,
		logo,
		mayWrite,
		onchanged
	}: {
		companyId: string;
		/** The SHA-256 of the file, or nothing. */
		logo?: string;
		mayWrite: boolean;
		onchanged: (settings: Schemas['InvoiceSettings']) => void;
	} = $props();

	const s = $derived(i18n.t.invoiceSettings);
	const address = $derived(
		`/api/v1/companies/${encodeURIComponent(companyId)}/invoice-settings/logo`
	);
	let files = $state<FileList | null>(null);
	let failure = $state('');
	let busy = $state(false);

	/* The file is the body of the request, and not JSON: not through `api`. */
	async function send(file: File) {
		if (busy) return;
		busy = true;
		failure = '';
		try {
			let response: Response;
			try {
				response = await fetch(address, {
					method: 'PUT',
					credentials: 'same-origin',
					headers: { 'Content-Type': 'application/octet-stream', ...csrfHeader() },
					body: file
				});
			} catch {
				throw new ApiError(0);
			}
			const body: unknown = await response.json().catch(() => ({}));
			if (!response.ok) throw refusal(response.status, body);
			toast.success(s.logoSaved);
			onchanged(body as Schemas['InvoiceSettings']);
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
			files = null;
		}
	}

	async function remove() {
		if (busy) return;
		busy = true;
		failure = '';
		try {
			onchanged(
				await unwrap(
					api.DELETE('/companies/{company}/invoice-settings/logo', {
						params: { path: { company: companyId } }
					})
				)
			);
			toast.success(s.logoRemoved);
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}
</script>

<div class="flex flex-col gap-1.5">
	<Label for="invoice-logo">{s.logo}</Label>
	<div class="flex flex-wrap items-center gap-4">
		{#if logo}
			<!-- On white, as it is on the paper. -->
			<img src="{address}?v={logo}" alt={s.logoAlt} class="h-14 max-w-60 rounded bg-white p-1" />
		{/if}
		{#if mayWrite}
			<input
				id="invoice-logo"
				type="file"
				accept="image/png,image/jpeg"
				class="text-sm file:mr-3 file:rounded-lg file:border file:bg-transparent file:px-3 file:py-1 file:text-sm"
				disabled={busy}
				aria-describedby="invoice-logo-help"
				bind:files
				onchange={() => files?.[0] && void send(files[0])}
			/>
			{#if logo}
				<Button type="button" variant="outline" size="sm" disabled={busy} onclick={remove}>
					{s.logoRemove}
				</Button>
			{/if}
		{/if}
	</div>
	<p id="invoice-logo-help" class="text-xs text-muted-foreground">{s.logoHelp}</p>
	{#if failure}<p class="text-xs text-destructive" role="alert">{failure}</p>{/if}
</div>
