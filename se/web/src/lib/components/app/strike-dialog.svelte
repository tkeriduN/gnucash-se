<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Marks a document on a posted voucher as the wrong one, with the reason.
It stays there, struck out: nothing is taken away from what is posted.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Props = {
		companyId: string;
		voucherId: string;
		/** Called with the voucher as it is then. */
		onstruck: (voucher: Schemas['Voucher']) => void;
	};
	let { companyId, voucherId, onstruck }: Props = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.documents);

	let open = $state(false);
	let document = $state({ id: '', name: '' });
	let reason = $state('');
	let reasonProblem = $state('');
	let failure = $state('');
	let saving = $state(false);

	export function openWith(which: { id: string; name: string }) {
		document = { id: which.id, name: which.name };
		reason = '';
		reasonProblem = '';
		failure = '';
		open = true;
	}

	async function refuse(problem: string) {
		reasonProblem = problem;
		await tick();
		globalThis.document.getElementById('strike-reason')?.focus();
	}

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		failure = '';
		if (!reason.trim()) return refuse(t.errors['document.reason-missing']);
		saving = true;
		try {
			const voucher = await unwrap(
				api.POST('/companies/{company}/vouchers/{voucher}/documents/{document}/strike', {
					params: { path: { company: companyId, voucher: voucherId, document: document.id } },
					body: { reason: reason.trim() }
				})
			);
			open = false;
			onstruck(voucher);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'reason') await refuse(problem.message);
			else failure = problem.message;
		} finally {
			saving = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{d.strikeTitle}</Dialog.Title>
			<Dialog.Description>{d.strikeBody(document.name)}</Dialog.Description>
		</Dialog.Header>
		<form id="strike-form" class="flex flex-col gap-4" novalidate onsubmit={submit}>
			<div class="flex flex-col gap-1.5">
				<Label for="strike-reason">{t.posting.reason} *</Label>
				<Textarea
					id="strike-reason"
					name="reason"
					required
					maxlength={1000}
					rows={3}
					aria-invalid={reasonProblem ? 'true' : undefined}
					aria-describedby={reasonProblem ? 'strike-reason-error' : undefined}
					bind:value={reason}
					oninput={() => (reasonProblem = '')}
				/>
				{#if reasonProblem}
					<p id="strike-reason-error" class="text-xs text-destructive">{reasonProblem}</p>
				{/if}
			</div>
			{#if failure}
				<Alert.Root variant="destructive">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="strike-form" disabled={saving}>{d.strike}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
