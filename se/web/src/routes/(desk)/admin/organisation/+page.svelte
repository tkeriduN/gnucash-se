<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The organisation that is chosen, for its administrators: its name, which
they change, and its short name, which is in the address of its page to
sign in at and is changed by whoever looks after the server.
Design: docs/design/24-organisations-and-operation.md, section 2.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { atLimit } from '#lib/organisations/registration.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const o = $derived(t.organisations);

	let organisation = $state<Schemas['Organisation'] | null>(null);
	let name = $state('');
	let failure = $state('');
	let saveFailure = $state('');
	let busy = $state(false);
	const address = $derived(organisation ? `${location.origin}/o/${organisation.short_name}` : '');

	/** What the organisation has of what it may have: a row for each
	 *  quota, with the numbers as they are read. */
	const rows = $derived.by(() => {
		if (!organisation) return [];
		const { usage, quotas } = organisation;
		const plain = (value: number) => new Intl.NumberFormat(i18n.language).format(value);
		const size = (value: number) => formatSize(value, i18n.language);
		return [
			{
				id: 'companies',
				label: o.companiesCount,
				used: usage.companies,
				limit: quotas.companies,
				write: plain
			},
			{ id: 'users', label: o.usageUsers, used: usage.users, limit: quotas.users, write: plain },
			{
				id: 'storage',
				label: o.usageStorage,
				used: usage.storage,
				limit: quotas.storage,
				write: size
			},
			{
				id: 'mail',
				label: o.usageMail,
				used: usage.mail_last_hour,
				limit: quotas.mail_per_hour,
				write: plain
			}
		];
	});

	onMount(async () => {
		try {
			organisation = await unwrap(api.GET('/organisation'));
			name = organisation.name;
		} catch (error) {
			failure = describeFailure(error).message;
		}
	});

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (busy || !organisation) return;
		busy = true;
		saveFailure = '';
		try {
			organisation = await unwrap(api.PATCH('/organisation', { body: { name: name.trim() } }));
			name = organisation.name;
			toast.success(o.renamed);
			// The name is in the frame and in the list of one's organisations.
			await session.refresh();
		} catch (error) {
			saveFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}
</script>

<svelte:head><title>{o.pageTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<h1 class="text-2xl font-semibold tracking-tight">{o.pageTitle}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{o.pageHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{t.desk.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if organisation === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<form class="flex max-w-md flex-col gap-4" novalidate onsubmit={save}>
			<div class="flex flex-col gap-1.5">
				<Label for="organisation-name">{o.nameLabel}</Label>
				<Input
					id="organisation-name"
					name="organisation-name"
					required
					maxlength={200}
					autocomplete="organization"
					aria-invalid={saveFailure ? true : undefined}
					aria-describedby={saveFailure ? 'organisation-name-failure' : undefined}
					bind:value={name}
				/>
			</div>
			{#if saveFailure}
				<Alert.Root variant="destructive" role="alert" id="organisation-name-failure">
					<Alert.Description>{saveFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div>
				<Button type="submit" disabled={busy || !name.trim() || name.trim() === organisation.name}>
					{t.common.save}
				</Button>
			</div>
		</form>

		<dl class="grid max-w-2xl grid-cols-[max-content_1fr] gap-x-6 gap-y-2 text-sm">
			<dt class="text-muted-foreground">{o.shortName}</dt>
			<dd>
				<span class="font-mono">{organisation.short_name}</span>
				<span class="ml-2 text-xs text-muted-foreground">{o.shortNameHelp}</span>
			</dd>
			<dt class="text-muted-foreground">{o.signInAddress}</dt>
			<dd class="font-mono text-xs break-all select-all" data-testid="sign-in-address">
				{address}
			</dd>
		</dl>

		<section class="flex flex-col gap-3" aria-labelledby="organisation-usage">
			<h2 id="organisation-usage" class="text-base font-semibold">{o.usageTitle}</h2>
			<p class="max-w-3xl text-sm text-muted-foreground">{o.usageHelp}</p>
			<div class="relative max-w-2xl overflow-x-auto rounded-lg border">
				<table class="w-full text-sm" data-testid="usage">
					<caption class="sr-only">{o.usageTitle}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-3 py-2 font-medium">{o.usageWhat}</th>
							<th scope="col" class="px-3 py-2 text-right font-medium">{o.usageUsed}</th>
							<th scope="col" class="px-3 py-2 text-right font-medium">{o.usageLimit}</th>
						</tr>
					</thead>
					<tbody>
						{#each rows as row (row.id)}
							<tr class="border-b last:border-b-0">
								<th scope="row" class="px-3 py-2 text-left font-normal">{row.label}</th>
								<td class="px-3 py-2 text-right tabular-nums">
									{row.write(row.used)}
									{#if atLimit(row.used, row.limit)}
										<Badge variant="destructive" class="ml-2">{o.usageFull}</Badge>
									{/if}
								</td>
								<td class="px-3 py-2 text-right tabular-nums">
									{row.limit === null ? o.usageNoLimit : row.write(row.limit)}
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
			{#if organisation.usage.storage_measured_at}
				<p class="text-xs text-muted-foreground">
					{o.usageMeasured(localMoment(organisation.usage.storage_measured_at))}
				</p>
			{/if}
		</section>
	{/if}
</div>
