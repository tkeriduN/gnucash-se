<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The voucher templates: what there is to start a voucher from. Everyone
who enters vouchers uses them; those who may, add, change and remove
them here.
-->
<script lang="ts">
	import PencilIcon from '@lucide/svelte/icons/pencil';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { toast } from 'svelte-sonner';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import TemplateDialog from '#lib/components/app/template-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatAmount } from '#lib/money.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import { loadTemplates, shareText, type Template } from '#lib/vouchers/templates.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.templates);
	const mayWrite = $derived(company.can('templates.write'));
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	let templates = $state<Template[]>([]);
	let books = $state<Books | null>(null);
	let loaded = $state(false);
	let failure = $state('');
	let dialog = $state<{ openWith: (template: Template | null) => void }>();

	/** Read the templates again: after every change of our own, and when
	 *  someone else turned out to have changed something. */
	async function load() {
		if (!company.info) return;
		try {
			[templates, books] = await Promise.all([
				loadTemplates(params.company),
				books ?? loadBooks(company.info)
			]);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	/* Once the company is known; what is read there does not start it again. */
	let asked = false;
	$effect(() => {
		if (!company.info || asked) return;
		asked = true;
		void load();
	});

	/* --- Removing ----------------------------------------------------- */

	let removing = $state<Template | null>(null);
	let removeOpen = $state(false);
	let removeFailure = $state('');
	let busy = $state(false);

	function askRemove(template: Template) {
		removing = template;
		removeFailure = '';
		removeOpen = true;
	}

	async function remove() {
		if (!removing || busy) return;
		busy = true;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/voucher-templates/{template}', {
					params: {
						path: { company: params.company, template: removing.id },
						header: { 'If-Match': `"${removing.etag}"` }
					}
				})
			);
			toast.success(m.removed(removing.name));
			removeOpen = false;
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				removeOpen = false;
				toast.error(problem.message);
				await load();
			} else removeFailure = problem.message;
		} finally {
			busy = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['voucher-templates'],
		() => load()
	);
</script>

<svelte:head><title>{m.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<h1 class="text-xl font-semibold">{m.title}</h1>
		{#if mayWrite && books}
			<Button onclick={() => dialog?.openWith(null)}>
				<PlusIcon aria-hidden="true" />
				{m.add}
			</Button>
		{/if}
	</div>
	<p class="max-w-3xl text-sm text-muted-foreground">{m.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if templates.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{m.empty}</p>
	{:else if templates.length > 0}
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="templates-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="templates-caption" class="sr-only">{m.caption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-56">{m.name}</Table.Head>
						<Table.Head scope="col" class="w-20">{m.series}</Table.Head>
						<Table.Head scope="col">{m.lines}</Table.Head>
						{#if mayWrite}
							<Table.Head scope="col" class="w-20">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each templates as template (template.id)}
						<Table.Row>
							<Table.Cell class="align-top font-medium whitespace-normal">
								{template.name}
								{#if template.text}
									<span class="block text-xs font-normal text-muted-foreground">
										{template.text}
									</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="align-top">{template.series ?? ''}</Table.Cell>
							<Table.Cell class="whitespace-normal">
								<ul class="flex flex-col gap-0.5">
									{#each template.lines as line, index (index)}
										<li class="flex gap-3">
											<span class="w-14 shrink-0 font-mono">{line.account_number ?? ''}</span>
											<span class="min-w-0 flex-1 truncate">
												{line.account_name ?? m.accountGone}
											</span>
											<span class="amount w-28 shrink-0">{shareText(line, show)}</span>
										</li>
									{/each}
								</ul>
							</Table.Cell>
							{#if mayWrite}
								<Table.Cell class="py-0 align-top">
									<span class="flex justify-end gap-1 pt-1">
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={m.edit(template.name)}
											disabled={!books}
											onclick={() => dialog?.openWith(template)}
										>
											<PencilIcon aria-hidden="true" />
										</Button>
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={m.remove(template.name)}
											onclick={() => askRemove(template)}
										>
											<Trash2Icon aria-hidden="true" />
										</Button>
									</span>
								</Table.Cell>
							{/if}
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
	{/if}
</div>

{#if books}
	<TemplateDialog
		bind:this={dialog}
		companyId={params.company}
		accounts={books.context.accounts}
		series={books.series}
		onsaved={load}
		onconflict={load}
	/>
{/if}

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{removing ? m.removeTitle(removing.name) : ''}</Dialog.Title>
			<Dialog.Description>{m.removeBody}</Dialog.Description>
		</Dialog.Header>
		{#if removeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{removeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removeOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={busy} onclick={remove}>
				{t.common.remove}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
