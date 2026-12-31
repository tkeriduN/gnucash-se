<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The books of a fiscal year as a SIE file, for an accountant, an auditor or
another program: the year and the type are chosen, the page says what the
file would hold, and the file is fetched. Nothing is changed.
Design: docs/design/20-sie-export.md.
-->
<script lang="ts">
	import DownloadIcon from '@lucide/svelte/icons/download';
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		fileAddress,
		firstChoice,
		query,
		types,
		type FiscalYear,
		type SieExport,
		type SieType
	} from '#lib/sie/export.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.sieExport);
	const to = $derived({ company: params.company });

	let years = $state<FiscalYear[] | null>(null);
	let year = $state('');
	let type = $state<SieType>('4');
	let preliminary = $state(false);
	let told = $state.raw<SieExport | null>(null);
	let failure = $state('');
	let asked = 0;

	const choice = $derived({ year, type, preliminary });

	async function loadYears(id: string) {
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/fiscal-years', { params: { path: { company: id } } })
			);
			if (id !== params.company) return;
			years = read.items.toSorted((a, b) => b.start.localeCompare(a.start));
			year = firstChoice(years, today());
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* What a file of the choice would hold. The latest question is the one
	 * that is answered. */
	async function look(id: string, wanted: typeof choice) {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/sie/export', {
					params: { path: { company: id }, query: query(wanted) }
				})
			);
			if (mine !== asked) return;
			told = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			told = null;
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		const id = params.company;
		untrack(() => {
			years = told = null;
			year = '';
			void loadYears(id);
		});
	});

	$effect(() => {
		const wanted = { year, type, preliminary };
		const id = params.company;
		if (wanted.year) untrack(() => void look(id, wanted));
	});
</script>

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-3xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{s.title}</h1>
	<p class="text-sm text-muted-foreground">{s.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if years === null}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if years.length === 0}
		<p class="text-sm" role="status">
			{s.noYears}
			{#if company.can('fiscal-years.read')}
				<a
					class="text-primary underline underline-offset-4"
					href={resolve('/c/[company]/fiscal-years', to)}
				>
					{t.nav.fiscalYears}
				</a>
			{/if}
		</p>
	{:else}
		<form
			class="flex flex-col gap-4 rounded-lg border p-4"
			onsubmit={(event) => event.preventDefault()}
		>
			<div class="flex max-w-xs flex-col gap-1.5">
				<Label for="sie-export-year">{s.year}</Label>
				<NativeSelect id="sie-export-year" bind:value={year}>
					{#each years as one (one.key)}
						<option value={one.key}>{one.start} – {one.end}</option>
					{/each}
				</NativeSelect>
			</div>

			<fieldset class="flex flex-col gap-2 text-sm">
				<legend class="mb-1.5 font-medium">{s.type}</legend>
				{#each types as one (one)}
					<label class="flex items-start gap-2">
						<input type="radio" class="mt-0.5 size-4" name="type" value={one} bind:group={type} />
						<span>
							<span class="font-medium">{s.types[one].name}</span>
							<span class="block text-muted-foreground">{s.types[one].holds}</span>
						</span>
					</label>
				{/each}
			</fieldset>

			<label class="flex items-center gap-2 text-sm">
				<Checkbox bind:checked={preliminary} />
				{s.preliminary}
			</label>
		</form>

		<section class="flex flex-col gap-3" aria-labelledby="sie-export-told">
			<h2 id="sie-export-told" class="text-base font-semibold">{s.toldTitle}</h2>
			{#if told}
				<ul class="flex list-disc flex-col gap-1 pl-5 text-sm" aria-live="polite">
					<li>{s.period(told.year.start, told.year.end)}</li>
					{#if told.previous}
						<li>{s.previous(told.previous.start, told.previous.end)}</li>
					{/if}
					<li>{s.accounts(told.accounts)}</li>
					{#if told.type === 4}
						<li>
							{s.vouchers(told.vouchers)}
							{#if told.voided > 0}{s.voided(told.voided)}{/if}
						</li>
					{/if}
					{#if told.preliminary > 0}
						<li>
							{told.posted_only
								? s.preliminaryOut(told.preliminary)
								: s.preliminaryIn(told.preliminary)}
						</li>
					{/if}
					{#if told.type >= 3 && told.objects > 0}
						<li>{s.objects(told.objects)}</li>
					{/if}
				</ul>
				{#if told.replaced > 0}
					<Alert.Root role="note">
						<Alert.Title>{s.replacedTitle}</Alert.Title>
						<Alert.Description>{s.replaced(told.replaced)}</Alert.Description>
					</Alert.Root>
				{/if}
				{#each told.remarks as remark (remark.code)}
					<Alert.Root role="note">
						<Alert.Title>{s.remarks[remark.code].title}</Alert.Title>
						<Alert.Description>{s.remarks[remark.code].text(remark.detail)}</Alert.Description>
					</Alert.Root>
				{/each}
				<div class="flex flex-wrap items-center gap-x-4 gap-y-2">
					<!-- eslint-disable svelte/no-navigation-without-resolve -- a file of the API -->
					<Button
						class="no-underline!"
						href={fileAddress(params.company, choice)}
						download={told.file_name}
						data-sveltekit-reload
					>
						<DownloadIcon aria-hidden="true" />
						{s.get}
					</Button>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
					<span class="text-sm text-muted-foreground">
						<span class="font-mono">{told.file_name}</span>, {formatSize(told.size, i18n.language)}
					</span>
				</div>
			{:else if !failure}
				<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
			{/if}
		</section>

		<p class="text-xs text-muted-foreground">
			{s.help}
			{#if company.can('posting.lock')}
				<a class="text-primary underline underline-offset-4" href={resolve('/c/[company]/sie', to)}>
					{s.toImport}
				</a>
			{/if}
		</p>
	{/if}
</div>
