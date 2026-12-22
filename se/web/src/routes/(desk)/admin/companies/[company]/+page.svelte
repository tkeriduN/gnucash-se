<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The members of a company, as an administrator of the organisation sees to
them: also of a company that they have no role in themselves. A company that
was only a try is taken away from here.
-->
<script lang="ts">
	import ArrowLeftIcon from '@lucide/svelte/icons/arrow-left';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import MembersPanel from '#lib/components/app/members-panel.svelte';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.desk);
	let name = $state('');

	$effect(() => {
		const id = params.company;
		void untrack(async () => {
			try {
				const all = await unwrap(api.GET('/companies', { params: { query: { all: true } } }));
				name = all.items.find((one) => one.id === id)?.name ?? '';
			} catch {
				// The panel says what is wrong.
			}
		});
	});

	let removeOpen = $state(false);
	let typed = $state('');
	let failure = $state('');
	let removing = $state(false);

	function openRemove() {
		typed = failure = '';
		removeOpen = true;
	}

	async function remove(event: SubmitEvent) {
		event.preventDefault();
		if (removing) return;
		if (typed !== name && typed.trim() !== name) {
			failure = i18n.error('company.name-differs');
			document.getElementById('remove-name')?.focus();
			return;
		}
		removing = true;
		failure = '';
		try {
			await unwrap(
				api.POST('/companies/{company}/removal', {
					params: { path: { company: params.company } },
					body: { name }
				})
			);
			toast.success(d.removed(name));
			removeOpen = false;
			await goto(resolve('/(desk)/admin/companies'));
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			removing = false;
		}
	}
</script>

<svelte:head><title>{name ? d.membersOf(name) : d.membersTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<a
		href={resolve('/(desk)/admin/companies')}
		class="flex items-center gap-1.5 text-sm text-muted-foreground underline-offset-2 hover:text-foreground hover:underline"
	>
		<ArrowLeftIcon class="size-4" aria-hidden="true" />
		{d.companiesTitle}
	</a>
	<h1 class="text-2xl font-semibold tracking-tight">
		{name ? d.membersOf(name) : d.membersTitle}
	</h1>
	<MembersPanel companyId={params.company} />

	{#if name && session.can('companies.remove')}
		<section class="flex flex-col items-start gap-3 border-t pt-6" aria-labelledby="remove-title">
			<h2 id="remove-title" class="text-base font-semibold">{d.removeTitle}</h2>
			<p class="max-w-3xl text-sm text-muted-foreground">{d.removeHelp}</p>
			<Button type="button" variant="destructive" onclick={openRemove}>{d.remove}</Button>
		</section>
	{/if}
</div>

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<form class="flex flex-col gap-4" novalidate onsubmit={remove}>
			<Dialog.Header>
				<Dialog.Title>{d.removeDialogTitle(name)}</Dialog.Title>
				<Dialog.Description>{d.removeDialogBody}</Dialog.Description>
			</Dialog.Header>
			<div class="flex flex-col gap-1.5">
				<Label for="remove-name">{d.removeName}</Label>
				<p class="text-sm font-medium break-words" id="remove-name-is">{name}</p>
				<Input
					id="remove-name"
					autocomplete="off"
					spellcheck="false"
					disabled={removing}
					aria-invalid={failure ? 'true' : undefined}
					aria-describedby="remove-name-is{failure ? ' remove-failure' : ''}"
					bind:value={typed}
					oninput={() => (failure = '')}
				/>
				{#if failure}
					<p id="remove-failure" class="text-sm text-destructive" role="alert">{failure}</p>
				{/if}
			</div>
			<Dialog.Footer>
				<Button
					type="button"
					variant="outline"
					disabled={removing}
					onclick={() => (removeOpen = false)}
				>
					{t.common.cancel}
				</Button>
				<Button type="submit" variant="destructive" disabled={removing}>{d.removeConfirm}</Button>
			</Dialog.Footer>
		</form>
	</Dialog.Content>
</Dialog.Root>
