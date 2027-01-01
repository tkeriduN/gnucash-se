<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The organisations on the server, for whoever looks after it: add one with
its first administrator, change its name and short name, shut it and open
it again, say what it may have, answer those who ask for an organisation
of their own, and read what was done to the server as a whole. Nothing in
an organisation is shown here: no company, no user, no log of its own;
only how much it has of what it may have.
Design: docs/design/24-organisations-and-operation.md, sections 2.6 and 3.
-->
<script lang="ts">
	import EllipsisIcon from '@lucide/svelte/icons/ellipsis';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import LogTable from '#lib/components/app/log-table.svelte';
	import SecretOnce from '#lib/components/app/secret-once.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		atLimit,
		quotaChange,
		quotaFields,
		type QuotaFields
	} from '#lib/organisations/registration.js';
	import { session } from '#lib/session.svelte.js';

	type Organisation = Schemas['Organisation'];
	type Registration = Schemas['Registration'];

	const t = $derived(i18n.t);
	const d = $derived(t.desk);
	const o = $derived(t.organisations);
	const r = $derived(t.registration);

	/** "3 / 10", or "3" where there is no limit. */
	function usedOf(used: number, limit: number | null, write: (value: number) => string) {
		return limit === null ? write(used) : `${write(used)} / ${write(limit)}`;
	}
	const plain = (value: number) => new Intl.NumberFormat(i18n.language).format(value);
	const size = (value: number) => formatSize(value, i18n.language);

	let organisations = $state<Organisation[] | null>(null);
	let failure = $state('');
	let entries = $state<Schemas['AuditEntry'][] | null>(null);
	let next = $state('');
	let logBusy = $state(false);

	async function load() {
		try {
			organisations = (await unwrap(api.GET('/organisations'))).items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	async function loadLog(more = false) {
		if (logBusy) return;
		logBusy = true;
		try {
			const page = await unwrap(
				api.GET('/server/audit-log', {
					params: { query: { limit: 25, ...(more && next ? { after: next } : {}) } }
				})
			);
			entries = more && entries ? [...entries, ...page.items] : page.items;
			next = page.next ?? '';
		} catch {
			// The organisations are shown without the log, then.
		} finally {
			logBusy = false;
		}
	}

	/* --- Those who ask for an organisation of their own ---------------------- */

	let registrations = $state<Registration[]>([]);
	/** The one that is being answered, and with what. */
	let deciding = $state<{ registration: Registration; approve: boolean } | null>(null);
	/** How the last answer went: whether the person was told, and the link
	 *  to hand over if they were not. */
	let decided = $state<Schemas['DecidedRegistration'] | null>(null);
	const waiting = $derived(registrations.filter((one) => one.state === 'waiting'));
	const answered = $derived(registrations.filter((one) => one.state !== 'waiting'));

	async function loadRegistrations() {
		try {
			registrations = (
				await unwrap(api.GET('/registrations', { params: { query: { all: true } } }))
			).items;
		} catch {
			// The organisations are shown without them, then.
		}
	}

	async function decide() {
		if (!deciding || busy) return;
		busy = true;
		const { registration, approve } = deciding;
		try {
			decided = await unwrap(
				api.POST('/registrations/{registration}/decision', {
					params: { path: { registration: registration.id } },
					body: { approve }
				})
			);
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			busy = false;
			deciding = null;
		}
		await loadRegistrations();
		await reload();
	}

	async function reload() {
		await load();
		await loadLog();
		// The names are also in the list of one's own organisations.
		await session.readOrganisations();
	}

	onMount(() => {
		void load();
		void loadLog();
		void loadRegistrations();
	});

	/* --- A new organisation, with its first administrator ------------------ */

	let addOpen = $state(false);
	let name = $state('');
	let shortName = $state('');
	let username = $state('');
	let displayName = $state('');
	let email = $state('');
	let addFailure = $state('');
	let busy = $state(false);
	/** What was just made: the link of a new administrator, shown once, or
	 *  that one who had an account was asked in. */
	let made = $state<Schemas['CreatedOrganisation'] | null>(null);

	function openAdd() {
		name = '';
		shortName = '';
		username = '';
		displayName = '';
		email = '';
		addFailure = '';
		addOpen = true;
	}

	async function add(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		addFailure = '';
		try {
			made = await unwrap(
				api.POST('/organisations', {
					body: {
						name: name.trim(),
						...(shortName.trim() ? { short_name: shortName.trim().toLowerCase() } : {}),
						administrator: {
							username: username.trim().toLowerCase(),
							...(displayName.trim() ? { display_name: displayName.trim() } : {}),
							...(email.trim() ? { email: email.trim() } : {})
						}
					}
				})
			);
			addOpen = false;
			await reload();
		} catch (error) {
			addFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	/* --- Another name or short name ----------------------------------------- */

	let edited = $state<Organisation | null>(null);
	let newName = $state('');
	let newShortName = $state('');
	let editFailure = $state('');
	/** What it may have, as it is typed: nothing is no limit. */
	let limits = $state<QuotaFields>({ companies: '', users: '', storage: '', mail: '' });

	function openEdit(organisation: Organisation) {
		edited = organisation;
		newName = organisation.name;
		newShortName = organisation.short_name;
		limits = quotaFields(organisation.quotas);
		editFailure = '';
	}

	async function edit(event: SubmitEvent) {
		event.preventDefault();
		if (!edited || busy) return;
		const quotas = quotaChange(limits, edited.quotas);
		if (quotas === null) {
			editFailure = i18n.error('quota.invalid');
			return;
		}
		busy = true;
		editFailure = '';
		const body: Schemas['OrganisationChange'] = {
			...(newName.trim() !== edited.name ? { name: newName.trim() } : {}),
			...(newShortName.trim().toLowerCase() !== edited.short_name
				? { short_name: newShortName.trim().toLowerCase() }
				: {}),
			...(Object.keys(quotas).length > 0 ? { quotas } : {})
		};
		try {
			if (Object.keys(body).length > 0) {
				await unwrap(
					api.PATCH('/organisations/{organisation}', {
						params: { path: { organisation: edited.id } },
						body
					})
				);
				toast.success(o.changed);
			}
			edited = null;
			await reload();
		} catch (error) {
			editFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	/* --- Shut, and opened again ---------------------------------------------- */

	/** The one that is about to be shut, while that is asked. */
	let shutting = $state<Organisation | null>(null);

	async function setShut(organisation: Organisation, suspended: boolean) {
		if (busy) return;
		busy = true;
		try {
			await unwrap(
				api.PATCH('/organisations/{organisation}', {
					params: { path: { organisation: organisation.id } },
					body: { suspended }
				})
			);
			toast.success(suspended ? o.suspendedNow(organisation.name) : o.reopened(organisation.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			busy = false;
			shutting = null;
		}
		await reload();
	}
</script>

<svelte:head><title>{o.serverTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h1 class="text-2xl font-semibold tracking-tight">{o.serverTitle}</h1>
		<Button type="button" onclick={openAdd}>{o.add}</Button>
	</div>
	<p class="max-w-3xl text-sm text-muted-foreground">{o.serverHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{d.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if organisations === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if organisations.length === 0}
		<p class="text-sm text-muted-foreground">{o.none}</p>
	{:else}
		<div class="relative overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{o.serverTitle}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{o.nameLabel}</th>
						<th scope="col" class="px-3 py-2 font-medium">{o.shortName}</th>
						<th scope="col" class="px-3 py-2 font-medium">{o.state}</th>
						<th scope="col" class="px-3 py-2 text-right font-medium">{o.companiesCount}</th>
						<th scope="col" class="px-3 py-2 text-right font-medium">{o.usersCount}</th>
						<th scope="col" class="px-3 py-2 text-right font-medium">{o.usageStorage}</th>
						<th scope="col" class="px-3 py-2 text-right font-medium">{o.usageMail}</th>
						<th scope="col" class="px-3 py-2 font-medium">{o.created}</th>
						<th scope="col" class="w-12 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each organisations as organisation (organisation.id)}
						{@const usage = organisation.usage}
						{@const quotas = organisation.quotas}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">{organisation.name}</th>
							<td class="px-3 py-2 font-mono text-xs">{organisation.short_name}</td>
							<td class="px-3 py-2">
								{#if organisation.suspended}
									<Badge variant="destructive">{o.suspended}</Badge>
								{:else}
									{o.active}
								{/if}
							</td>
							<td
								class="px-3 py-2 text-right whitespace-nowrap tabular-nums"
								class:text-destructive={atLimit(usage.companies, quotas.companies)}
							>
								{usedOf(usage.companies, quotas.companies, plain)}
							</td>
							<td
								class="px-3 py-2 text-right whitespace-nowrap tabular-nums"
								class:text-destructive={atLimit(usage.users, quotas.users)}
							>
								{usedOf(usage.users, quotas.users, plain)}
							</td>
							<td
								class="px-3 py-2 text-right whitespace-nowrap tabular-nums"
								class:text-destructive={atLimit(usage.storage, quotas.storage)}
							>
								{usedOf(usage.storage, quotas.storage, size)}
							</td>
							<td
								class="px-3 py-2 text-right whitespace-nowrap tabular-nums"
								class:text-destructive={atLimit(usage.mail_last_hour, quotas.mail_per_hour)}
							>
								{usedOf(usage.mail_last_hour, quotas.mail_per_hour, plain)}
							</td>
							<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
								{localMoment(organisation.created_at)}
							</td>
							<td class="px-3 py-1.5">
								<DropdownMenu.Root>
									<DropdownMenu.Trigger>
										{#snippet child({ props })}
											<Button
												{...props}
												variant="ghost"
												size="icon"
												aria-label={o.actionsFor(organisation.name)}
												title={o.actionsFor(organisation.name)}
											>
												<EllipsisIcon aria-hidden="true" />
											</Button>
										{/snippet}
									</DropdownMenu.Trigger>
									<DropdownMenu.Content align="end" class="w-64">
										<DropdownMenu.Item onSelect={() => openEdit(organisation)}>
											{o.edit}
										</DropdownMenu.Item>
										<DropdownMenu.Separator />
										{#if organisation.suspended}
											<DropdownMenu.Item onSelect={() => setShut(organisation, false)}>
												{o.reopen}
											</DropdownMenu.Item>
										{:else}
											<DropdownMenu.Item onSelect={() => (shutting = organisation)}>
												{o.suspend}
											</DropdownMenu.Item>
										{/if}
									</DropdownMenu.Content>
								</DropdownMenu.Root>
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}

	{#if session.registration !== 'closed' || registrations.length > 0}
		<section class="flex flex-col gap-3" aria-labelledby="server-registrations">
			<h2 id="server-registrations" class="text-base font-semibold">{r.listTitle}</h2>
			<p class="max-w-3xl text-sm text-muted-foreground">
				{session.registration === 'approval'
					? r.listHelpApproval
					: session.registration === 'open'
						? r.listHelpOpen
						: r.listHelpClosed}
			</p>
			{#if registrations.length === 0}
				<p class="text-sm text-muted-foreground">{r.listNone}</p>
			{:else}
				<!-- A row that has been answered has no button: the table is then
				     reached with the keyboard by itself, to be scrolled sideways. -->
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="relative overflow-x-auto rounded-lg border"
					role="group"
					aria-label={r.listTitle}
					tabindex="0"
				>
					<table class="w-full text-sm" data-testid="registrations">
						<caption class="sr-only">{r.listTitle}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="px-3 py-2 font-medium">{r.organisation}</th>
								<th scope="col" class="px-3 py-2 font-medium">{d.username}</th>
								<th scope="col" class="px-3 py-2 font-medium">{d.displayName}</th>
								<th scope="col" class="px-3 py-2 font-medium">{d.email}</th>
								<th scope="col" class="px-3 py-2 font-medium">{r.asked}</th>
								<th scope="col" class="px-3 py-2 font-medium">{o.state}</th>
							</tr>
						</thead>
						<tbody>
							{#each [...waiting, ...answered] as registration (registration.id)}
								<tr class="border-b last:border-b-0">
									<th scope="row" class="px-3 py-2 text-left font-medium">
										{registration.organisation}
									</th>
									<td class="px-3 py-2 font-mono text-xs">{registration.username}</td>
									<td class="px-3 py-2">{registration.display_name}</td>
									<td class="px-3 py-2 break-all">{registration.email}</td>
									<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
										{localMoment(registration.confirmed_at ?? registration.created_at)}
									</td>
									<td class="px-3 py-1.5">
										{#if registration.state === 'waiting'}
											<div class="flex flex-wrap gap-2">
												<Button
													type="button"
													size="sm"
													aria-label={r.approveOne(registration.organisation)}
													onclick={() => (deciding = { registration, approve: true })}
												>
													{r.approve}
												</Button>
												<Button
													type="button"
													size="sm"
													variant="outline"
													aria-label={r.refuseOne(registration.organisation)}
													onclick={() => (deciding = { registration, approve: false })}
												>
													{r.refuse}
												</Button>
											</div>
										{:else if registration.state === 'approved'}
											{r.approved}
										{:else}
											<Badge variant="outline">{r.refused}</Badge>
										{/if}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
			{/if}
		</section>
	{/if}

	{#if entries}
		<section class="flex flex-col gap-3" aria-labelledby="server-log">
			<h2 id="server-log" class="text-base font-semibold">{o.serverLogTitle}</h2>
			<p class="max-w-3xl text-sm text-muted-foreground">{o.serverLogHelp}</p>
			<LogTable {entries} caption={o.serverLogTitle} companies={null} />
			{#if next}
				<div>
					<Button type="button" variant="outline" disabled={logBusy} onclick={() => loadLog(true)}>
						{d.more}
					</Button>
				</div>
			{/if}
		</section>
	{/if}
</div>

<Dialog.Root
	open={shutting !== null}
	onOpenChange={(open: boolean) => {
		if (!open) shutting = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{o.suspendTitle(shutting?.name ?? '')}</Dialog.Title>
			<Dialog.Description>{o.suspendBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (shutting = null)}>
				{t.common.cancel}
			</Button>
			<Button
				type="button"
				variant="destructive"
				disabled={busy}
				onclick={() => shutting && setShut(shutting, true)}
			>
				{o.suspend}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={deciding !== null}
	onOpenChange={(open: boolean) => {
		if (!open) deciding = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		{#if deciding}
			<Dialog.Header>
				<Dialog.Title>
					{deciding.approve
						? r.approveTitle(deciding.registration.organisation)
						: r.refuseTitle(deciding.registration.organisation)}
				</Dialog.Title>
				<Dialog.Description>
					{deciding.approve
						? r.approveBody(deciding.registration.username)
						: r.refuseBody(deciding.registration.email)}
				</Dialog.Description>
			</Dialog.Header>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (deciding = null)}>
					{t.common.cancel}
				</Button>
				<Button
					type="button"
					variant={deciding.approve ? 'default' : 'destructive'}
					disabled={busy}
					onclick={decide}
				>
					{deciding.approve ? r.approve : r.refuse}
				</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={decided !== null}
	onOpenChange={(open: boolean) => {
		if (!open) decided = null;
	}}
>
	<Dialog.Content class="sm:max-w-lg">
		{#if decided}
			<Dialog.Header>
				<Dialog.Title>
					{decided.registration.state === 'approved'
						? r.approvedTitle(decided.registration.organisation)
						: r.refusedTitle(decided.registration.organisation)}
				</Dialog.Title>
				<Dialog.Description>
					{decided.told ? r.told(decided.registration.email) : r.notTold}
				</Dialog.Description>
			</Dialog.Header>
			{#if decided.link?.url}
				<SecretOnce
					id="registration-link"
					label={d.linkTitle(decided.registration.username)}
					value={decided.link.url}
				/>
				<p class="text-sm text-muted-foreground">
					{d.linkExpires(localMoment(decided.link.expires_at))}
				</p>
			{/if}
			<Dialog.Footer>
				<Button type="button" onclick={() => (decided = null)}>{d.done}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={addOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{o.add}</Dialog.Title>
			<Dialog.Description>{o.addBody}</Dialog.Description>
		</Dialog.Header>
		<form id="organisation-form" class="flex flex-col gap-4" novalidate onsubmit={add}>
			<div class="flex flex-col gap-1.5">
				<Label for="new-organisation-name">{o.nameLabel} *</Label>
				<Input
					id="new-organisation-name"
					name="new-organisation-name"
					required
					maxlength={200}
					autocomplete="off"
					bind:value={name}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="new-organisation-short-name">{o.shortName}</Label>
				<Input
					id="new-organisation-short-name"
					name="new-organisation-short-name"
					maxlength={40}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-describedby="new-organisation-short-name-help"
					bind:value={shortName}
				/>
				<p id="new-organisation-short-name-help" class="text-xs text-muted-foreground">
					{o.shortNameMade}
				</p>
			</div>
			<fieldset class="flex flex-col gap-4 rounded-lg border p-3">
				<legend class="px-1 text-sm font-medium">{o.firstAdministrator}</legend>
				<div class="flex flex-col gap-1.5">
					<Label for="new-organisation-username">{d.username} *</Label>
					<Input
						id="new-organisation-username"
						name="new-organisation-username"
						required
						maxlength={64}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						aria-describedby="new-organisation-username-help"
						bind:value={username}
					/>
					<p id="new-organisation-username-help" class="text-xs text-muted-foreground">
						{d.usernameHelp}
					</p>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="new-organisation-display-name">{d.displayName}</Label>
					<Input
						id="new-organisation-display-name"
						name="new-organisation-display-name"
						maxlength={200}
						autocomplete="off"
						bind:value={displayName}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="new-organisation-email">{d.email}</Label>
					<Input
						id="new-organisation-email"
						name="new-organisation-email"
						type="email"
						maxlength={254}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						aria-describedby="new-organisation-email-help"
						bind:value={email}
					/>
					<p id="new-organisation-email-help" class="text-xs text-muted-foreground">
						{o.adminNewOnly}
					</p>
				</div>
			</fieldset>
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
			<Button
				type="submit"
				form="organisation-form"
				disabled={busy || !name.trim() || !username.trim()}
			>
				{t.common.add}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={made !== null}
	onOpenChange={(open: boolean) => {
		if (!open) made = null;
	}}
>
	<Dialog.Content class="sm:max-w-lg">
		{#if made}
			<Dialog.Header>
				<Dialog.Title>{o.madeInvitedTitle(made.organisation.name)}</Dialog.Title>
				<Dialog.Description>
					{made.link ? d.linkBody : o.madeInvited(made.administrator.username)}
				</Dialog.Description>
			</Dialog.Header>
			{#if made.link}
				<SecretOnce
					id="organisation-link"
					label={d.linkTitle(made.administrator.username)}
					value={made.link.url ?? ''}
				/>
				<p class="text-sm text-muted-foreground">
					{d.linkExpires(localMoment(made.link.expires_at))}
				</p>
			{/if}
			<Dialog.Footer>
				<Button type="button" onclick={() => (made = null)}>{d.done}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={edited !== null}
	onOpenChange={(open: boolean) => {
		if (!open) edited = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		{#if edited}
			<Dialog.Header>
				<Dialog.Title>{o.editTitle(edited.name)}</Dialog.Title>
				<Dialog.Description>{o.shortNameWarning}</Dialog.Description>
			</Dialog.Header>
			<form id="organisation-edit-form" class="flex flex-col gap-4" novalidate onsubmit={edit}>
				<div class="flex flex-col gap-1.5">
					<Label for="edit-organisation-name">{o.nameLabel}</Label>
					<Input
						id="edit-organisation-name"
						name="edit-organisation-name"
						required
						maxlength={200}
						autocomplete="off"
						bind:value={newName}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="edit-organisation-short-name">{o.shortName}</Label>
					<Input
						id="edit-organisation-short-name"
						name="edit-organisation-short-name"
						required
						maxlength={40}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						bind:value={newShortName}
					/>
				</div>
				<fieldset class="flex flex-col gap-3 rounded-lg border p-3">
					<legend class="px-1 text-sm font-medium">{o.quotasTitle}</legend>
					<p id="edit-organisation-quotas-help" class="text-xs text-muted-foreground">
						{o.quotasHelp}
					</p>
					<div class="grid grid-cols-1 gap-3 sm:grid-cols-2">
						{#each [{ key: 'companies', label: o.companiesCount }, { key: 'users', label: o.usageUsers }, { key: 'storage', label: o.quotaStorage }, { key: 'mail', label: o.quotaMail }] as const as one (one.key)}
							<div class="flex flex-col gap-1.5">
								<Label for="edit-organisation-quota-{one.key}">{one.label}</Label>
								<Input
									id="edit-organisation-quota-{one.key}"
									name="edit-organisation-quota-{one.key}"
									inputmode="numeric"
									maxlength={9}
									autocomplete="off"
									placeholder={o.usageNoLimit}
									aria-describedby="edit-organisation-quotas-help"
									bind:value={limits[one.key]}
								/>
							</div>
						{/each}
					</div>
				</fieldset>
				{#if editFailure}
					<Alert.Root variant="destructive" role="alert">
						<Alert.Description>{editFailure}</Alert.Description>
					</Alert.Root>
				{/if}
			</form>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (edited = null)}>
					{t.common.cancel}
				</Button>
				<Button
					type="submit"
					form="organisation-edit-form"
					disabled={busy || !newName.trim() || !newShortName.trim()}
				>
					{t.common.save}
				</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>
