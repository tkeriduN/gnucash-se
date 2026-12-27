<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Every company of the organisation, for its administrator: make a new one
with a chart of accounts, and see to who the members of each are. The
books of a company are opened only by one who has a role in it.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	let companies = $state<Schemas['CompanyAccess'][] | null>(null);
	let charts = $state<Schemas['ChartTemplate'][]>([]);
	let failure = $state('');
	let timer: ReturnType<typeof setTimeout> | undefined;

	async function load() {
		clearTimeout(timer);
		try {
			companies = (await unwrap(api.GET('/companies', { params: { query: { all: true } } }))).items;
			failure = '';
			// A company that was just made is being read in: look again.
			if (companies.some((one) => one.state === 'loading'))
				timer = setTimeout(() => void load(), 1000);
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}
	onMount(() => {
		void load();
		return () => clearTimeout(timer);
	});

	let addOpen = $state(false);
	let name = $state('');
	let organisationNumber = $state('');
	let chart = $state('');
	let language = $state<'sv' | 'en'>('sv');
	let addFailure = $state('');
	let busy = $state(false);
	/* One key for one try to make a company: asked again after a lost
	 * answer, it is the same company and not a second one. */
	let key = '';

	async function openAdd() {
		name = '';
		organisationNumber = '';
		language = i18n.language;
		addFailure = '';
		key = idempotencyKey();
		addOpen = true;
		try {
			charts = (
				await unwrap(
					api.GET('/chart-templates', { params: { query: { language: i18n.language } } })
				)
			).items.filter((one) => one.begin_with);
			chart = charts[0]?.id ?? '';
		} catch (error) {
			addFailure = describeFailure(error).message;
		}
	}

	async function add(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		if (!name.trim()) {
			addFailure = i18n.error('company.name-missing');
			return;
		}
		busy = true;
		addFailure = '';
		try {
			const made = await unwrap(
				api.POST('/companies', {
					params: { header: { 'Idempotency-Key': key } },
					body: {
						name: name.trim(),
						...(organisationNumber.trim()
							? { organisation_number: organisationNumber.trim() }
							: {}),
						...(chart ? { chart } : {}),
						language
					}
				})
			);
			addOpen = false;
			toast.success(d.companyMade(made.name));
			await load();
		} catch (error) {
			addFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}
</script>

<svelte:head><title>{d.companiesTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h1 class="text-2xl font-semibold tracking-tight">{d.companiesTitle}</h1>
		<Button type="button" onclick={openAdd}>{d.addCompany}</Button>
	</div>
	<p class="max-w-3xl text-sm text-muted-foreground">{d.companiesHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{d.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if companies === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{d.companiesTitle}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{d.companyName}</th>
						<th scope="col" class="px-3 py-2 font-medium">{t.company.organisationNumber}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.state}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.myRole}</th>
						<th scope="col" class="px-3 py-2"><span class="sr-only">{d.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each companies as one (one.id)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">{one.name}</th>
							<td class="px-3 py-2">{one.organisation_number ?? ''}</td>
							<td class="px-3 py-2">{t.session.companyStates[one.state]}</td>
							<td class="px-3 py-2">{one.role ? t.session.roles[one.role] : d.noRole}</td>
							<td class="px-3 py-1.5">
								<div class="flex justify-end gap-2">
									<Button
										variant="outline"
										size="sm"
										href={resolve('/(desk)/admin/companies/[company]', { company: one.id })}
										aria-label={d.membersOf(one.name)}
									>
										{d.members}
									</Button>
									{#if one.role}
										<Button
											variant="outline"
											size="sm"
											href={resolve('/c/[company]', { company: one.id })}
											aria-label={d.openCompany(one.name)}
										>
											{d.open}
										</Button>
									{/if}
								</div>
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}
</div>

<Dialog.Root bind:open={addOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{d.addCompany}</Dialog.Title>
			<Dialog.Description>{d.addCompanyBody}</Dialog.Description>
		</Dialog.Header>
		<form id="company-form" class="flex flex-col gap-4" novalidate onsubmit={add}>
			<div class="flex flex-col gap-1.5">
				<Label for="new-company-name">{d.companyName} *</Label>
				<Input
					id="new-company-name"
					name="new-company-name"
					required
					maxlength={200}
					autocomplete="off"
					bind:value={name}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="new-company-number">{t.company.organisationNumber}</Label>
				<Input
					id="new-company-number"
					name="new-company-number"
					class="w-44"
					maxlength={40}
					autocomplete="off"
					bind:value={organisationNumber}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="new-company-chart">{d.chart}</Label>
				<NativeSelect id="new-company-chart" name="new-company-chart" bind:value={chart}>
					{#each charts as one (one.id)}
						<option value={one.id}>{one.title}</option>
					{/each}
					<option value="">{d.noChart}</option>
				</NativeSelect>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="new-company-language">{d.bookLanguage}</Label>
				<NativeSelect
					id="new-company-language"
					name="new-company-language"
					class="w-44"
					aria-describedby="new-company-language-help"
					bind:value={language}
				>
					<option value="sv">{t.settings.swedish}</option>
					<option value="en">{t.settings.english}</option>
				</NativeSelect>
				<p id="new-company-language-help" class="text-xs text-muted-foreground">
					{d.bookLanguageHelp}
				</p>
			</div>
			{#if addFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{addFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (addOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="company-form" disabled={busy}>{d.create}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
