<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The organisation's sign-in services (OpenID Connect), for an administrator
of the organisation: add one, change it, turn it off and take it away. The
client secret is typed here and sent to the server, which seals it; it is
never read back. The address that the service has to be told to send the
browser back to is shown, to copy.
Design: docs/design/22-sign-in.md, section 3.
-->
<script lang="ts">
	import EllipsisIcon from '@lucide/svelte/icons/ellipsis';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import SecretOnce from './secret-once.svelte';

	type Service = Schemas['SignInService'];

	const t = $derived(i18n.t);
	const f = $derived(t.signInServices);

	let services = $state<Service[] | null>(null);
	let failure = $state('');

	async function load() {
		try {
			services = (await unwrap(api.GET('/sign-in-services'))).items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	onMount(() => void load());

	/* --- Add one, or change one ----------------------------------------- */

	let formOpen = $state(false);
	/** The service that is being changed; null while one is added. */
	let edited = $state<Service | null>(null);
	let id = $state('');
	let name = $state('');
	let issuer = $state('');
	let clientId = $state('');
	let clientSecret = $state('');
	let trustEmail = $state(false);
	let createUsers = $state(false);
	let enabled = $state(true);
	let formFailure = $state('');
	let failedField = $state('');
	let busy = $state(false);

	const tidyId = $derived(id.trim().toLowerCase());
	const validId = $derived(/^[a-z0-9](?:[a-z0-9-]{0,30}[a-z0-9])$/.test(tidyId));
	/** Where the service is to send the browser back: what has to be
	 *  registered with it. */
	const callback = $derived(
		edited
			? `${location.origin}/sign-in/${edited.id}/callback`
			: validId
				? `${location.origin}/sign-in/${tidyId}/callback`
				: ''
	);
	const otherIssuer = $derived(edited !== null && issuer.trim() !== edited.issuer);

	function openAdd() {
		edited = null;
		id = '';
		name = '';
		issuer = '';
		clientId = '';
		clientSecret = '';
		trustEmail = false;
		createUsers = false;
		enabled = true;
		formFailure = '';
		failedField = '';
		formOpen = true;
	}

	function openEdit(service: Service) {
		edited = service;
		id = service.id;
		name = service.name;
		issuer = service.issuer;
		clientId = service.client_id;
		clientSecret = '';
		trustEmail = service.trust_email;
		createUsers = service.create_users;
		enabled = service.enabled;
		formFailure = '';
		failedField = '';
		formOpen = true;
	}

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		formFailure = '';
		failedField = '';
		try {
			if (edited) {
				const body: Schemas['SignInServiceChange'] = {
					name: name.trim(),
					client_id: clientId.trim(),
					trust_email: trustEmail,
					create_users: createUsers,
					enabled,
					...(otherIssuer ? { issuer: issuer.trim() } : {}),
					...(clientSecret ? { client_secret: clientSecret } : {})
				};
				const saved = await unwrap(
					api.PATCH('/sign-in-services/{service}', {
						params: { path: { service: edited.id } },
						body
					})
				);
				toast.success(f.saved(saved.name));
			} else {
				const added = await unwrap(
					api.POST('/sign-in-services', {
						body: {
							id: tidyId,
							name: name.trim(),
							issuer: issuer.trim(),
							client_id: clientId.trim(),
							client_secret: clientSecret,
							trust_email: trustEmail,
							create_users: createUsers,
							enabled
						}
					})
				);
				toast.success(f.added(added.name));
			}
			clientSecret = '';
			formOpen = false;
			await load();
		} catch (error) {
			const said = describeFailure(error);
			formFailure = said.message;
			failedField = said.field;
		} finally {
			busy = false;
		}
	}

	/* --- Take one away --------------------------------------------------- */

	let removing = $state<Service | null>(null);
	let removeBusy = $state(false);

	async function remove() {
		if (!removing || removeBusy) return;
		const service = removing;
		removeBusy = true;
		try {
			await unwrap(
				api.DELETE('/sign-in-services/{service}', { params: { path: { service: service.id } } })
			);
			toast.success(f.removed(service.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			removeBusy = false;
			removing = null;
		}
		await load();
	}
</script>

<section class="flex flex-col gap-3" aria-labelledby="sign-in-services-title">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h2 id="sign-in-services-title" class="text-base font-semibold">{f.title}</h2>
		<Button type="button" variant="outline" onclick={openAdd}>{f.add}</Button>
	</div>
	<p class="max-w-3xl text-sm text-muted-foreground">{f.help}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{t.desk.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if services === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if services.length === 0}
		<p class="text-sm text-muted-foreground">{f.none}</p>
	{:else}
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{f.title}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{f.name}</th>
						<th scope="col" class="px-3 py-2 font-medium">{f.issuer}</th>
						<th scope="col" class="px-3 py-2 font-medium">{f.state}</th>
						<th scope="col" class="px-3 py-2 text-right font-medium">{f.linked}</th>
						<th scope="col" class="w-12 px-3 py-2">
							<span class="sr-only">{t.desk.actions}</span>
						</th>
					</tr>
				</thead>
				<tbody>
					{#each services as service (service.id)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">
								{service.name}
								<span class="block font-mono text-xs font-normal text-muted-foreground">
									{service.id}
								</span>
							</th>
							<td class="px-3 py-2 break-all">{service.issuer}</td>
							<td class="px-3 py-2">
								<span class="flex flex-wrap items-center gap-1.5">
									{service.enabled ? f.on : f.off}
									{#if service.trust_email}
										<Badge variant="secondary">{f.trustsEmail}</Badge>
									{/if}
									{#if service.create_users}
										<Badge variant="secondary">{f.createsUsers}</Badge>
									{/if}
								</span>
							</td>
							<td class="px-3 py-2 text-right tabular-nums">{service.users}</td>
							<td class="px-3 py-1.5">
								<DropdownMenu.Root>
									<DropdownMenu.Trigger>
										{#snippet child({ props })}
											<Button
												{...props}
												variant="ghost"
												size="icon"
												aria-label={f.actionsFor(service.name)}
												title={f.actionsFor(service.name)}
											>
												<EllipsisIcon aria-hidden="true" />
											</Button>
										{/snippet}
									</DropdownMenu.Trigger>
									<DropdownMenu.Content align="end" class="w-48">
										<DropdownMenu.Item onSelect={() => openEdit(service)}>
											{f.edit}
										</DropdownMenu.Item>
										<DropdownMenu.Separator />
										<DropdownMenu.Item onSelect={() => (removing = service)}>
											{f.remove}
										</DropdownMenu.Item>
									</DropdownMenu.Content>
								</DropdownMenu.Root>
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}
</section>

<Dialog.Root bind:open={formOpen}>
	<Dialog.Content class="max-h-[90vh] overflow-y-auto sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{edited ? f.editTitle(edited.name) : f.addTitle}</Dialog.Title>
		</Dialog.Header>
		<form id="service-form" class="flex flex-col gap-4" novalidate onsubmit={save}>
			<div class="flex flex-col gap-1.5">
				<Label for="service-name">{f.name} *</Label>
				<Input
					id="service-name"
					name="service-name"
					required
					maxlength={60}
					autocomplete="off"
					aria-describedby="service-name-help"
					aria-invalid={failedField === 'name' ? 'true' : undefined}
					bind:value={name}
				/>
				<p id="service-name-help" class="text-xs text-muted-foreground">{f.nameHelp}</p>
			</div>
			{#if !edited}
				<div class="flex flex-col gap-1.5">
					<Label for="service-id">{f.id} *</Label>
					<Input
						id="service-id"
						name="service-id"
						required
						maxlength={32}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						class="font-mono"
						aria-describedby="service-id-help"
						aria-invalid={failedField === 'id' ? 'true' : undefined}
						bind:value={id}
					/>
					<p id="service-id-help" class="text-xs text-muted-foreground">{f.idHelp}</p>
				</div>
			{/if}
			<div class="flex flex-col gap-1.5">
				<Label for="service-issuer">{f.issuer} *</Label>
				<Input
					id="service-issuer"
					name="service-issuer"
					type="url"
					required
					maxlength={500}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					placeholder="https://"
					aria-describedby="service-issuer-help"
					aria-invalid={failedField === 'issuer' ? 'true' : undefined}
					bind:value={issuer}
				/>
				<p id="service-issuer-help" class="text-xs text-muted-foreground">
					{f.issuerHelp}
					{#if otherIssuer}{f.issuerChangeHelp}{/if}
				</p>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="service-client-id">{f.clientId} *</Label>
				<Input
					id="service-client-id"
					name="service-client-id"
					required
					maxlength={255}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-invalid={failedField === 'client_id' ? 'true' : undefined}
					bind:value={clientId}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="service-client-secret">
					{f.clientSecret}{edited && !otherIssuer ? '' : ' *'}
				</Label>
				<Input
					id="service-client-secret"
					name="service-client-secret"
					type="password"
					required={!edited || otherIssuer}
					maxlength={1000}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-describedby="service-client-secret-help"
					aria-invalid={failedField === 'client_secret' ? 'true' : undefined}
					bind:value={clientSecret}
				/>
				<p id="service-client-secret-help" class="text-xs text-muted-foreground">
					{f.clientSecretHelp}
					{#if edited && !otherIssuer}{f.clientSecretKeep}{/if}
				</p>
			</div>
			{#if callback}
				<div class="flex flex-col gap-1.5">
					<SecretOnce id="service-callback" label={f.callback} value={callback} />
					<p class="text-xs text-muted-foreground">{f.callbackHelp}</p>
				</div>
			{:else}
				<p class="text-xs text-muted-foreground">{f.callbackNeedsId}</p>
			{/if}
			<div class="flex flex-col gap-1">
				<div class="flex items-center gap-2">
					<Checkbox
						id="service-trust-email"
						bind:checked={trustEmail}
						aria-describedby="service-trust-email-help"
					/>
					<Label for="service-trust-email">{f.trustEmail}</Label>
				</div>
				<p id="service-trust-email-help" class="text-xs text-muted-foreground">
					{f.trustEmailHelp}
				</p>
			</div>
			<div class="flex flex-col gap-1">
				<div class="flex items-center gap-2">
					<Checkbox
						id="service-create-users"
						bind:checked={createUsers}
						aria-describedby="service-create-users-help"
					/>
					<Label for="service-create-users">{f.createUsers}</Label>
				</div>
				<p id="service-create-users-help" class="text-xs text-muted-foreground">
					{f.createUsersHelp}
				</p>
			</div>
			<div class="flex flex-col gap-1">
				<div class="flex items-center gap-2">
					<Checkbox
						id="service-enabled"
						bind:checked={enabled}
						aria-describedby="service-enabled-help"
					/>
					<Label for="service-enabled">{f.enabled}</Label>
				</div>
				<p id="service-enabled-help" class="text-xs text-muted-foreground">{f.enabledHelp}</p>
			</div>
			{#if formFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{formFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (formOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="service-form" disabled={busy}>
				{edited ? t.common.save : t.common.add}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={removing !== null}
	onOpenChange={(open: boolean) => {
		if (!open) removing = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{f.removeTitle(removing?.name ?? '')}</Dialog.Title>
			<Dialog.Description>{f.removeBody(removing?.users ?? 0)}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removing = null)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={removeBusy} onclick={remove}>
				{f.removeConfirm}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
