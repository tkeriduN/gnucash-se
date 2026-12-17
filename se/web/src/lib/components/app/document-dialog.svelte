<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The name of a supporting document and a note about it. The file itself is
never changed.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Document = Schemas['Document'];
	type Props = {
		companyId: string;
		/** Called with the document as it is then. */
		onsaved: (document: Document) => void;
	};
	let { companyId, onsaved }: Props = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.documents);

	let open = $state(false);
	let id = '';
	let etag = '';
	let name = $state('');
	let note = $state('');
	let nameProblem = $state('');
	let failure = $state('');
	let saving = $state(false);

	export function openWith(document: Document) {
		({ id, etag, name } = document);
		note = document.note ?? '';
		nameProblem = '';
		failure = '';
		open = true;
	}

	async function refuse(problem: string) {
		nameProblem = problem;
		await tick();
		document.getElementById('document-name')?.focus();
	}

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		failure = '';
		if (!name.trim()) return refuse(t.errors['document.name-missing']);
		saving = true;
		try {
			const changed = await unwrap(
				api.PATCH('/companies/{company}/documents/{document}', {
					params: {
						path: { company: companyId, document: id },
						header: { 'If-Match': `"${etag}"` }
					},
					body: { name: name.trim(), note: note.trim() }
				})
			);
			open = false;
			onsaved(changed);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'name') await refuse(problem.message);
			else failure = problem.message;
		} finally {
			saving = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{d.editTitle}</Dialog.Title>
			<Dialog.Description>{d.editBody}</Dialog.Description>
		</Dialog.Header>
		<form id="document-form" class="flex flex-col gap-4" novalidate onsubmit={submit}>
			<div class="flex flex-col gap-1.5">
				<Label for="document-name">{d.name} *</Label>
				<Input
					id="document-name"
					name="name"
					required
					autocomplete="off"
					maxlength={200}
					aria-invalid={nameProblem ? 'true' : undefined}
					aria-describedby={nameProblem ? 'document-name-error' : undefined}
					bind:value={name}
					oninput={() => (nameProblem = '')}
				/>
				{#if nameProblem}
					<p id="document-name-error" class="text-xs text-destructive">{nameProblem}</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="document-note">{d.note}</Label>
				<Textarea id="document-note" name="note" maxlength={1000} rows={3} bind:value={note} />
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
			<Button type="submit" form="document-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
