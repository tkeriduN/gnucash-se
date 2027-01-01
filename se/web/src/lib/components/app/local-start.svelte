<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The start of the program on a person's own machine: the companies that
are on it. Each is opened in a window of its own, and this page is the
way from one to another. Here a company is set up, written to one file
and read in from one, and taken away; and here the program is ended.
Design: docs/design/23-local-mode-and-packages.md, section 3.
-->
<script lang="ts">
	import CopyIcon from '@lucide/svelte/icons/copy';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, ApiError, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { openApart, startWindow, windowOf } from '#lib/local/windows.js';

	type Company = Schemas['CompanyAccess'];

	const t = $derived(i18n.t);
	const l = $derived(t.local);
	const d = $derived(t.desk);

	let companies = $state<Company[] | null>(null);
	let backups = $state<Schemas['Backup'][] | null>(null);
	let where = $state<Schemas['Local'] | null>(null);
	let failure = $state('');
	let backupsFailure = $state('');
	/** The program: it runs, it was told to end here, or it answers no more. */
	let program = $state<'running' | 'ended' | 'gone'>('running');
	let timer: ReturnType<typeof setTimeout> | undefined;

	/* Asked now and then: a company that is being read in is seen to come
	 * ready, and the program is told that a window is still open (it ends
	 * by itself when nobody has asked for a while). */
	async function load() {
		clearTimeout(timer);
		if (program === 'ended') return;
		try {
			companies = (await unwrap(api.GET('/companies'))).items;
			program = 'running';
			failure = '';
		} catch (error) {
			if (error instanceof ApiError && error.status === 0) program = 'gone';
			else failure = describeFailure(error).message;
		}
		const soon = companies?.some((one) => one.state === 'loading') ?? false;
		timer = setTimeout(() => void load(), soon ? 1000 : 30_000);
	}

	async function loadBackups() {
		try {
			backups = (await unwrap(api.GET('/local/backups'))).items;
			backupsFailure = '';
		} catch (error) {
			backupsFailure = describeFailure(error).message;
		}
	}

	onMount(() => {
		// Named, so that the windows of the companies find their way back.
		window.name = startWindow;
		void load();
		void loadBackups();
		void unwrap(api.GET('/local'))
			.then((found) => (where = found))
			.catch(() => {});
		return () => clearTimeout(timer);
	});

	/* --- A new company ---------------------------------------------------- */

	let addOpen = $state(false);
	let name = $state('');
	let organisationNumber = $state('');
	/** The template of the chart; 'sie' for books from another program. */
	let begin = $state('');
	let language = $state<'sv' | 'en'>('sv');
	let charts = $state<Schemas['ChartTemplate'][]>([]);
	let addFailure = $state('');
	let busy = $state(false);
	let made = $state<{ id: string; name: string; sie: boolean } | null>(null);
	/* One key for one try: asked again after a lost answer, it is the same
	 * company and not a second one. */
	let key = '';

	async function openAdd() {
		name = '';
		organisationNumber = '';
		language = i18n.language;
		addFailure = '';
		made = null;
		key = idempotencyKey();
		addOpen = true;
		try {
			charts = (
				await unwrap(
					api.GET('/chart-templates', { params: { query: { language: i18n.language } } })
				)
			).items.filter((one) => one.begin_with);
			begin = charts[0]?.id ?? '';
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
		const sie = begin === 'sie';
		try {
			const company = await unwrap(
				api.POST('/companies', {
					params: { header: { 'Idempotency-Key': key } },
					body: {
						name: name.trim(),
						...(organisationNumber.trim()
							? { organisation_number: organisationNumber.trim() }
							: {}),
						...(begin && !sie ? { chart: begin } : {}),
						language
					}
				})
			);
			made = { id: company.id, name: company.name, sie };
			await load();
		} catch (error) {
			addFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	/* --- To a file, and from one ------------------------------------------ */

	let backingUp = $state('');
	let restoring = $state('');

	async function backUp(company: Company) {
		if (backingUp) return;
		backingUp = company.id;
		try {
			const file = await unwrap(api.POST('/local/backups', { body: { company: company.id } }));
			toast.success(l.backedUp(file.file));
			await loadBackups();
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			backingUp = '';
		}
	}

	async function restore(file: string) {
		if (restoring) return;
		restoring = file;
		try {
			const back = await unwrap(api.POST('/local/backups/restore', { body: { file } }));
			toast.success(l.restored(back.company.name));
			if (back.documents.missing > 0 || back.documents.changed > 0)
				toast.warning(l.restoredIncomplete(back.documents.missing, back.documents.changed));
			await load();
		} catch (error) {
			toast.error(
				error instanceof ApiError && error.code === 'company.exists'
					? l.restoreExists
					: describeFailure(error).message
			);
		} finally {
			restoring = '';
		}
	}

	/* --- Taken away ------------------------------------------------------- */

	let removeOpen = $state(false);
	let removeOf = $state<Company | null>(null);
	let typed = $state('');
	let removeFailure = $state('');
	let removing = $state(false);

	function openRemove(company: Company) {
		removeOf = company;
		typed = '';
		removeFailure = '';
		removeOpen = true;
	}

	async function remove(event: SubmitEvent) {
		event.preventDefault();
		if (removing || !removeOf) return;
		if (typed !== removeOf.name) {
			removeFailure = i18n.error('company.name-differs');
			return;
		}
		removing = true;
		removeFailure = '';
		try {
			await unwrap(
				api.POST('/companies/{company}/removal', {
					params: { path: { company: removeOf.id } },
					body: { name: removeOf.name }
				})
			);
			toast.success(d.removed(removeOf.name));
			removeOpen = false;
			await load();
		} catch (error) {
			removeFailure = describeFailure(error).message;
		} finally {
			removing = false;
		}
	}

	/* --- The end of the program ------------------------------------------- */

	let quitOpen = $state(false);
	let quitFailure = $state('');

	async function quit() {
		quitFailure = '';
		try {
			await unwrap(api.POST('/local/quit'));
			clearTimeout(timer);
			program = 'ended';
			quitOpen = false;
		} catch (error) {
			quitFailure = describeFailure(error).message;
		}
	}

	async function copy(path: string) {
		try {
			await navigator.clipboard.writeText(path);
			toast.success(l.copied);
		} catch {
			// No clipboard to write to: the path is on the page to be selected.
		}
	}

	const places = $derived(
		where
			? [
					{ label: l.whereCompanies, path: where.companies_dir },
					{ label: l.whereBackups, path: where.backup_dir },
					{ label: l.whereTrash, path: where.trash_dir }
				]
			: []
	);
	const minutes = $derived(where ? Math.round(where.quit_after_ms / 60_000) : 0);
</script>

<svelte:window onfocus={() => void load()} />

{#if program === 'ended'}
	<div class="mx-auto flex max-w-xl flex-col gap-2 py-12 text-center" role="status">
		<h1 class="text-2xl font-semibold tracking-tight">{l.endedTitle}</h1>
		<p class="text-sm text-muted-foreground">{l.ended}</p>
	</div>
{:else}
	<div class="mx-auto flex max-w-3xl flex-col gap-10">
		{#if program === 'gone'}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Title>{l.goneTitle}</Alert.Title>
				<Alert.Description>{l.gone}</Alert.Description>
			</Alert.Root>
		{/if}

		<section class="flex flex-col gap-4" aria-labelledby="local-companies">
			<div class="flex flex-wrap items-center justify-between gap-3">
				<h1 id="local-companies" class="text-2xl font-semibold tracking-tight">{l.title}</h1>
				<Button type="button" onclick={openAdd}>{l.add}</Button>
			</div>
			<p class="text-sm text-muted-foreground">{l.intro}</p>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if companies === null}
				{#if !failure && program === 'running'}
					<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
				{/if}
			{:else if companies.length === 0}
				<p class="rounded-lg border border-dashed px-4 py-6 text-sm text-muted-foreground">
					{l.none}
				</p>
			{:else}
				<ul class="flex flex-col gap-2" aria-label={l.list}>
					{#each companies as one (one.id)}
						<li
							class="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-lg border bg-background px-4 py-3"
						>
							<span class="flex min-w-0 flex-1 basis-48 flex-col">
								<span class="truncate font-medium">{one.name}</span>
								{#if one.organisation_number}
									<span class="text-sm text-muted-foreground">{one.organisation_number}</span>
								{/if}
							</span>
							{#if one.state === 'loading' || one.state === 'unavailable'}
								<Badge variant="outline">{t.session.companyStates[one.state]}</Badge>
							{/if}
							<span class="flex flex-wrap items-center gap-2">
								<Button
									variant="ghost"
									size="sm"
									disabled={backingUp !== ''}
									onclick={() => backUp(one)}
								>
									{backingUp === one.id ? l.backingUp : l.backUp}
									<span class="sr-only">: {one.name}</span>
								</Button>
								<Button variant="ghost" size="sm" onclick={() => openRemove(one)}>
									{l.remove}
									<span class="sr-only">{one.name}</span>
								</Button>
								<Button
									size="sm"
									href={resolve('/c/[company]', { company: one.id })}
									target={windowOf(one.id)}
									onclick={(event: MouseEvent) => openApart(event, one.id)}
								>
									{l.open}
									<span class="sr-only">{one.name}, {l.opensApart}</span>
								</Button>
							</span>
						</li>
					{/each}
				</ul>
			{/if}
		</section>

		<section class="flex flex-col gap-3" aria-labelledby="local-backups">
			<div class="flex flex-wrap items-center justify-between gap-3">
				<h2 id="local-backups" class="text-lg font-semibold">{l.backups}</h2>
				<Button variant="outline" size="sm" onclick={() => loadBackups()}>{l.refresh}</Button>
			</div>
			<p class="text-sm text-muted-foreground">{l.backupsHelp}</p>
			{#if backupsFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{backupsFailure}</Alert.Description>
				</Alert.Root>
			{:else if backups === null}
				<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
			{:else if backups.length === 0}
				<p class="text-sm text-muted-foreground">{l.noBackups}</p>
			{:else}
				<div class="relative overflow-x-auto rounded-lg border">
					<table class="w-full text-sm">
						<caption class="sr-only">{l.backups}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-2 font-medium">{l.backupCompany}</th>
								<th scope="col" class="px-3 py-2 font-medium">{l.backupMade}</th>
								<th scope="col" class="px-3 py-2 font-medium">{l.backupFile}</th>
								<th scope="col" class="px-3 py-2 text-right font-medium">{l.backupDocuments}</th>
								<th scope="col" class="px-3 py-2 text-right font-medium">{l.backupSize}</th>
								<th scope="col" class="px-3 py-2"><span class="sr-only">{d.actions}</span></th>
							</tr>
						</thead>
						<tbody>
							{#each backups as one (one.file)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-2 text-left font-medium">{one.name}</th>
									<td class="px-3 py-2 whitespace-nowrap tabular-nums">
										{localMoment(one.made_at)}
									</td>
									<td class="min-w-56 px-3 py-2 font-mono text-xs break-all">{one.file}</td>
									<td class="px-3 py-2 text-right tabular-nums">{one.documents}</td>
									<td class="px-3 py-2 text-right whitespace-nowrap tabular-nums">
										{formatSize(one.size, i18n.language)}
									</td>
									<td class="px-3 py-1.5 text-right">
										<Button
											variant="outline"
											size="sm"
											disabled={restoring !== ''}
											onclick={() => restore(one.file)}
										>
											{restoring === one.file ? l.restoring : l.restore}
											<span class="sr-only">{one.file}</span>
										</Button>
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
			{/if}
		</section>

		{#if places.length > 0}
			<section class="flex flex-col gap-3" aria-labelledby="local-where">
				<h2 id="local-where" class="text-lg font-semibold">{l.where}</h2>
				<p class="text-sm text-muted-foreground">{l.whereHelp}</p>
				<dl class="flex flex-col gap-3 text-sm">
					{#each places as place (place.label)}
						<div class="flex flex-col gap-1">
							<dt class="text-muted-foreground">{place.label}</dt>
							<dd class="flex items-center gap-2">
								<code
									class="min-w-0 flex-1 rounded-md bg-muted px-2 py-1 font-mono text-xs break-all"
								>
									{place.path}
								</code>
								<Button variant="ghost" size="icon-sm" onclick={() => copy(place.path)}>
									<CopyIcon aria-hidden="true" />
									<span class="sr-only">{l.copy}: {place.label}</span>
								</Button>
							</dd>
						</div>
					{/each}
				</dl>
			</section>
		{/if}

		<section class="flex flex-col items-start gap-3 border-t pt-6" aria-labelledby="local-quit">
			<h2 id="local-quit" class="sr-only">{l.quit}</h2>
			{#if minutes > 0}
				<p class="text-sm text-muted-foreground">{l.quitHelp(minutes)}</p>
			{/if}
			<Button
				variant="outline"
				onclick={() => {
					quitFailure = '';
					quitOpen = true;
				}}
			>
				{l.quit}
			</Button>
		</section>
	</div>
{/if}

<Dialog.Root bind:open={addOpen}>
	<Dialog.Content class="sm:max-w-md">
		{#if made}
			<Dialog.Header>
				<Dialog.Title>{l.made(made.name)}</Dialog.Title>
				<Dialog.Description>{made.sie ? l.fromSieHelp : l.intro}</Dialog.Description>
			</Dialog.Header>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (addOpen = false)}>
					{t.common.close}
				</Button>
				<Button
					href={made.sie
						? resolve('/c/[company]/sie', { company: made.id })
						: resolve('/c/[company]', { company: made.id })}
					target={windowOf(made.id)}
					onclick={() => (addOpen = false)}
				>
					{made.sie ? l.madeSie : l.madeOpen}
				</Button>
			</Dialog.Footer>
		{:else}
			<Dialog.Header>
				<Dialog.Title>{l.add}</Dialog.Title>
				<Dialog.Description>{l.addBody}</Dialog.Description>
			</Dialog.Header>
			<form id="local-company-form" class="flex flex-col gap-4" novalidate onsubmit={add}>
				<div class="flex flex-col gap-1.5">
					<Label for="local-company-name">{d.companyName} *</Label>
					<Input
						id="local-company-name"
						name="local-company-name"
						required
						maxlength={200}
						autocomplete="off"
						bind:value={name}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="local-company-number">{t.company.organisationNumber}</Label>
					<Input
						id="local-company-number"
						name="local-company-number"
						class="w-44"
						maxlength={40}
						autocomplete="off"
						bind:value={organisationNumber}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="local-company-begin">{l.startWith}</Label>
					<NativeSelect
						id="local-company-begin"
						name="local-company-begin"
						aria-describedby={begin === 'sie' ? 'local-company-begin-help' : undefined}
						bind:value={begin}
					>
						{#each charts as one (one.id)}
							<option value={one.id}>{one.title}</option>
						{/each}
						<option value="sie">{l.fromSie}</option>
						<option value="">{d.noChart}</option>
					</NativeSelect>
					{#if begin === 'sie'}
						<p id="local-company-begin-help" class="text-xs text-muted-foreground">
							{l.fromSieHelp}
						</p>
					{/if}
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="local-company-language">{d.bookLanguage}</Label>
					<NativeSelect
						id="local-company-language"
						name="local-company-language"
						class="w-44"
						aria-describedby="local-company-language-help"
						bind:value={language}
					>
						<option value="sv">{t.settings.swedish}</option>
						<option value="en">{t.settings.english}</option>
					</NativeSelect>
					<p id="local-company-language-help" class="text-xs text-muted-foreground">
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
				<Button type="submit" form="local-company-form" disabled={busy}>{d.create}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		{#if removeOf}
			<form class="flex flex-col gap-4" novalidate onsubmit={remove}>
				<Dialog.Header>
					<Dialog.Title>{d.removeDialogTitle(removeOf.name)}</Dialog.Title>
					<Dialog.Description>{l.removeBody}</Dialog.Description>
				</Dialog.Header>
				<div class="flex flex-col gap-1.5">
					<Label for="local-remove-name">{d.removeName}</Label>
					<p class="text-sm font-medium break-words" id="local-remove-name-is">{removeOf.name}</p>
					<Input
						id="local-remove-name"
						autocomplete="off"
						spellcheck="false"
						disabled={removing}
						aria-invalid={removeFailure ? 'true' : undefined}
						aria-describedby="local-remove-name-is{removeFailure ? ' local-remove-failure' : ''}"
						bind:value={typed}
						oninput={() => (removeFailure = '')}
					/>
					{#if removeFailure}
						<p id="local-remove-failure" class="text-sm text-destructive" role="alert">
							{removeFailure}
						</p>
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
					<Button type="submit" variant="destructive" disabled={removing}>
						{d.removeConfirm}
					</Button>
				</Dialog.Footer>
			</form>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={quitOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{l.quit}</Dialog.Title>
			<Dialog.Description>{l.quitBody}</Dialog.Description>
		</Dialog.Header>
		{#if quitFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{quitFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (quitOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" onclick={quit}>{l.quitConfirm}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
