<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2027 Isak Adamssvärd

The system documentation ("systemdokumentation", docs/design/25): the
description of how the books are kept, which the server writes out of
what the books hold. It is shown as it is now, or as a version that was
kept; the company's own words in it are written here.
-->
<script lang="ts">
	import ArchiveIcon from '@lucide/svelte/icons/archive';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteURLSearchParams } from 'svelte/reactivity';
	import { goto } from '$app/navigation';
	import { page } from '$app/state';
	import { api, idempotencyKey, unwrap, ApiError, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ChangedElsewhere from '#lib/components/app/changed-elsewhere.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import ReportOutput from '#lib/components/app/report-output.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import {
		anchor,
		askedVersion,
		cells,
		heading,
		lengthOf,
		longestNote,
		notePlaces,
		notesForm,
		sameNotes,
		tidy,
		tooLong,
		type NoteField,
		type NotesForm,
		type Version
	} from '#lib/system-documentation/document.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.systemDocumentation);
	const n = $derived(d.notes);
	const mayWrite = $derived(company.can('system-documentation.write'));

	/* Which one is shown is in the address: a version, or the document as
	 * it is now. */
	const asked = $derived(askedVersion(page.url.searchParams.get('version')));

	function show(version: string) {
		const query = new SvelteURLSearchParams(page.url.searchParams.toString());
		if (version) query.set('version', version);
		else query.delete('version');
		const text = query.toString();
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(page.url.pathname + (text ? `?${text}` : ''), { reset: false });
	}

	let now = $state.raw<Schemas['SystemDocumentation'] | null>(null);
	let versions = $state.raw<Version[]>([]);
	let kept = $state.raw<Schemas['SystemDocumentationKept'] | null>(null);
	let failure = $state('');
	let missing = $state(false);
	let loaded = $state(false);
	let count = 0;

	/* The company's own words as they are being written, and the saved
	 * ones that they began as. */
	let form = $state<NotesForm>(notesForm(undefined));
	let saved = $state.raw<Schemas['SystemDocumentationNotes'] | undefined>(undefined);
	let elsewhere = $state('');
	const untouched = $derived(sameNotes(form, saved));

	async function load(by: readonly string[] = [], fresh = false) {
		const mine = ++count;
		const to = { path: { company: params.company } };
		try {
			const [document, list, version] = await Promise.all([
				unwrap(api.GET('/companies/{company}/system-documentation', { params: to })),
				unwrap(api.GET('/companies/{company}/system-documentation/versions', { params: to })),
				asked === undefined
					? null
					: unwrap(
							api.GET('/companies/{company}/system-documentation/versions/{version}', {
								params: { path: { company: params.company, version: asked } }
							})
						).catch((error: unknown) => {
							if (error instanceof ApiError && error.status === 404) return undefined;
							throw error;
						})
			]);
			if (mine !== count) return;
			now = document;
			versions = list.items;
			kept = version ?? null;
			missing = version === undefined;
			failure = '';
			/* What is being written stays; but when somebody else has saved
			 * other words meanwhile, that is said. */
			if (fresh || untouched || saved === undefined) {
				form = notesForm(document.notes);
				saved = document.notes;
				elsewhere = '';
				wrong = { field: '', message: '' };
			} else if (document.notes.etag !== saved.etag) {
				elsewhere = live.who(by);
				writing = true;
			}
		} catch (error) {
			if (mine !== count) return;
			failure = describeFailure(error).message;
		} finally {
			if (mine === count) loaded = true;
		}
	}

	$effect(() => {
		void [params.company, asked];
		untrack(() => void load());
	});

	follow(
		() => [
			'system-documentation',
			'accounts',
			'series',
			'voucher-templates',
			'company',
			'fiscal-years',
			'invoice-settings'
		],
		(by) => load(by)
	);

	const shown = $derived(asked === undefined ? now?.document : kept?.document);
	const places = $derived(now ? notePlaces(now.document) : []);
	const when = (version: Version) => localMoment(version.kept_at);
	const reason = (version: Version) => d.reasons[version.reason];
	const title = $derived(asked !== undefined && kept ? `${d.title}, v${kept.number}` : d.title);

	/* --- Keeping a version ----------------------------------------------- */

	let keeping = $state(false);
	let keepFailure = $state('');

	async function keep() {
		if (!now || keeping) return;
		keeping = true;
		keepFailure = '';
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/system-documentation/versions', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: { fingerprint: now.fingerprint }
				})
			);
			toast.success(d.kept(made.number));
			await load();
		} catch (error) {
			keepFailure = describeFailure(error).message;
			// It is not what was shown any more: show what it is.
			if (error instanceof ApiError && error.status === 409) await load();
		} finally {
			keeping = false;
		}
	}

	/* --- The company's own words ----------------------------------------- */

	let saving = $state(false);
	/** The form is unfolded. */
	let writing = $state(false);
	let wrong = $state({ field: '', message: '' });
	let conflict = $state(false);

	const left = (field: NoteField) => longestNote - lengthOf(form[field]);

	async function save() {
		if (!saved || saving) return;
		conflict = false;
		const long = tooLong(form);
		if (long) {
			wrong = { field: long, message: n.tooLong(-left(long)) };
			await tick();
			document.getElementById(`note-${long}`)?.focus();
			return;
		}
		wrong = { field: '', message: '' };
		saving = true;
		try {
			await unwrap(
				api.PUT('/companies/{company}/system-documentation/notes', {
					params: {
						path: { company: params.company },
						header: { 'If-Match': `"${saved.etag}"` }
					},
					body: {
						bookkeeping: tidy(form.bookkeeping),
						archive: tidy(form.archive),
						other_systems: tidy(form.other_systems),
						other: tidy(form.other)
					}
				})
			);
			toast.success(n.saved);
			await load([], true);
		} catch (error) {
			const said = describeFailure(error);
			conflict = said.conflict;
			wrong = { field: said.field || 'form', message: conflict ? n.conflict : said.message };
			await tick();
			document.getElementById(`note-${said.field}`)?.focus();
		} finally {
			saving = false;
		}
	}

	function reset() {
		form = notesForm(saved);
		wrong = { field: '', message: '' };
		conflict = false;
	}
</script>

<svelte:head><title>{d.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-5xl flex-col gap-6">
	<div class="flex flex-col gap-2 print:hidden">
		<h1 class="text-xl font-semibold">{d.title}</h1>
		<p class="max-w-3xl text-sm text-muted-foreground">{d.intro}</p>
	</div>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if now}
		<search class="flex flex-wrap items-end gap-3">
			<div class="flex flex-col gap-1.5">
				<Label for="documentation-version">{d.show}</Label>
				<NativeSelect
					id="documentation-version"
					class="w-auto max-w-full"
					value={asked === undefined ? '' : String(asked)}
					onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
						show(event.currentTarget.value)}
				>
					<option value="">{d.asNow}</option>
					{#each versions as version (version.number)}
						<option value={String(version.number)}>
							{d.versionOption(version.number, when(version), reason(version))}
						</option>
					{/each}
					{#if asked !== undefined && missing}
						<option value={String(asked)}>{d.noVersion}</option>
					{/if}
				</NativeSelect>
			</div>
			{#if shown}
				<ReportOutput
					companyId={params.company}
					address={pdfAddress(
						asked === undefined
							? '/system-documentation'
							: `/system-documentation/versions/${asked}`,
						{},
						i18n.language
					)}
					{title}
					period={asked !== undefined && kept ? when(kept) : today()}
				/>
			{/if}
		</search>

		{#if asked !== undefined}
			{#if missing}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description class="flex flex-col items-start gap-2">
						<p>{d.noVersion}</p>
						<Button type="button" variant="outline" size="sm" onclick={() => show('')}>
							{d.showNow}
						</Button>
					</Alert.Description>
				</Alert.Root>
			{:else if kept}
				<p class="text-sm" role="status" data-documentation-state="version">
					{d.state.version(kept.number, when(kept), kept.kept_by ?? '', reason(kept))}
				</p>
			{/if}
		{:else}
			<div class="flex flex-wrap items-center gap-3">
				<p
					class="text-sm"
					role="status"
					data-documentation-state={now.changed ? 'changed' : 'same'}
				>
					{#if !now.kept}
						{d.state.none}
					{:else if now.changed}
						{d.state.changed(now.kept.number, when(now.kept))}
					{:else}
						{d.state.same(now.kept.number, when(now.kept))}
					{/if}
				</p>
				{#if mayWrite && now.changed}
					<Button type="button" variant="outline" disabled={keeping} onclick={keep}>
						<ArchiveIcon aria-hidden="true" />
						{d.keep}
					</Button>
				{/if}
			</div>
			{#if keepFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{keepFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if !mayWrite}
				<p class="text-sm text-muted-foreground">{n.readOnly}</p>
			{/if}
		{/if}

		{#if asked === undefined && mayWrite && places.length > 0}
			<!-- Folded until it is asked for: the document is what most come for. -->
			<section class="rounded-lg border" aria-labelledby="notes-heading">
				<details bind:open={writing}>
					<summary
						class="cursor-pointer rounded-lg px-4 py-3 outline-none focus-visible:ring-3 focus-visible:ring-ring/50"
					>
						<h2 id="notes-heading" class="inline font-medium">{n.title}</h2>
						{#if !untouched}
							<span class="ml-2 text-sm text-muted-foreground">{n.unsaved}</span>
						{/if}
					</summary>
					<div class="flex flex-col gap-4 px-4 pb-4">
						<p class="max-w-3xl text-sm text-muted-foreground">{n.intro}</p>
						<PresenceNote resource="system-documentation" editing={!untouched} />
						{#if elsewhere}
							<ChangedElsewhere who={elsewhere} onread={() => void load([], true)} />
						{/if}
						<form
							id="notes-form"
							class="flex flex-col gap-4"
							novalidate
							onsubmit={(event) => {
								event.preventDefault();
								void save();
							}}
						>
							{#each places as place (place.field)}
								{@const over = left(place.field) < 0}
								{@const failed = wrong.field === place.field}
								<div class="flex flex-col gap-1.5">
									<Label for="note-{place.field}">{place.title}</Label>
									<Textarea
										id="note-{place.field}"
										class="max-h-[16lh]"
										rows={3}
										aria-describedby="note-{place.field}-help"
										aria-invalid={over || failed ? 'true' : undefined}
										bind:value={form[place.field]}
									/>
									<p id="note-{place.field}-help" class="text-xs text-muted-foreground">
										{n.where(place.section)}
										{#if failed}
											<span class="text-destructive">{wrong.message}</span>
										{:else if over}
											<span class="text-destructive">{n.tooLong(-left(place.field))}</span>
										{:else if left(place.field) <= 500}
											{n.left(left(place.field))}
										{/if}
									</p>
								</div>
							{/each}
							{#if wrong.field === 'form'}
								<Alert.Root variant="destructive" role="alert">
									<Alert.Description class="flex flex-col items-start gap-2">
										<p>{wrong.message}</p>
										{#if conflict}
											<Button
												type="button"
												variant="outline"
												size="sm"
												onclick={() => void load([], true)}
											>
												{t.live.readAgain}
											</Button>
										{/if}
									</Alert.Description>
								</Alert.Root>
							{/if}
							<div class="flex flex-wrap items-center gap-3">
								<Button type="submit" disabled={saving || untouched}>{n.save}</Button>
								<Button
									type="button"
									variant="outline"
									disabled={saving || untouched}
									onclick={reset}
								>
									{n.reset}
								</Button>
							</div>
						</form>
					</div>
				</details>
			</section>
		{/if}

		{#if shown}
			<article class="flex flex-col gap-8" lang={shown.language} aria-labelledby="document-title">
				<header class="flex flex-col gap-2 border-b pb-4">
					<h2 id="document-title" class="text-lg font-semibold text-balance">{shown.title}</h2>
					<p class="text-sm">
						{shown.company.name}{#if shown.company.organisation_number}, {shown.company
								.organisation_number}{/if}
					</p>
					<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
						{#each shown.about as one (one.label)}
							<dt class="text-muted-foreground">{one.label}</dt>
							<dd class="break-words">{one.value}</dd>
						{/each}
					</dl>
				</header>

				<nav aria-labelledby="contents-heading" class="print:hidden">
					<h3 id="contents-heading" class="mb-2 text-sm font-medium">{d.contents}</h3>
					<ol class="grid gap-x-8 gap-y-1 text-sm sm:grid-cols-2">
						{#each shown.sections as section, index (section.id)}
							<li>
								<a class="inline-block py-1 underline underline-offset-4" href="#{anchor(section)}">
									{heading(section, index)}
								</a>
							</li>
						{/each}
					</ol>
				</nav>

				{#each shown.sections as section, index (section.id)}
					<section
						id={anchor(section)}
						class="flex scroll-mt-20 flex-col gap-3"
						aria-labelledby="{anchor(section)}-title"
					>
						<div>
							<h3 id="{anchor(section)}-title" class="text-base font-semibold text-balance">
								{heading(section, index)}
							</h3>
							{#if section.basis}
								<p class="text-xs text-muted-foreground">{section.basis}</p>
							{/if}
						</div>
						{#each section.blocks as block, place (place)}
							{#if block.type === 'text'}
								<p class="max-w-[75ch] text-sm whitespace-pre-line">{block.text}</p>
							{:else if block.type === 'heading'}
								<h4 class="mt-2 text-sm font-semibold">{block.text}</h4>
							{:else if block.type === 'table'}
								{@const columns = block.columns ?? []}
								<!-- A wide table scrolls inside its own frame, and the keyboard has
								     to be able to reach that frame to scroll it. -->
								<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
								<div
									class="relative max-w-full overflow-x-auto rounded-lg border"
									role="region"
									tabindex="0"
									aria-label={block.title || d.tableOf(section.title)}
								>
									<table class="w-full text-sm">
										<caption
											class={block.title
												? 'border-b bg-muted/50 px-3 py-2 text-left font-medium'
												: 'sr-only'}
										>
											{block.title || d.tableOf(section.title)}
										</caption>
										<thead class="text-left text-xs text-muted-foreground">
											<tr class="border-b">
												{#each columns as column, at (at)}
													<th scope="col" class="px-3 py-2 font-medium">{column}</th>
												{/each}
											</tr>
										</thead>
										<tbody>
											{#each block.rows ?? [] as row, at (at)}
												<tr class="border-b align-top last:border-b-0">
													{#each cells(row, columns.length) as cell, column (column)}
														<td class="px-3 py-1.5 break-words whitespace-pre-line">{cell}</td>
													{/each}
												</tr>
											{/each}
										</tbody>
									</table>
								</div>
							{:else if block.type === 'note'}
								<div class="max-w-[75ch] rounded-lg border-l-4 bg-muted/40 px-4 py-3 text-sm">
									<h4 class="font-semibold">{block.title}</h4>
									{#if block.text}
										<p class="whitespace-pre-line">{block.text}</p>
									{:else}
										<p class="text-muted-foreground">{block.empty}</p>
									{/if}
								</div>
							{/if}
						{/each}
					</section>
				{/each}
			</article>
		{/if}
	{/if}
</div>
