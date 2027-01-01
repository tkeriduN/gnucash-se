<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The organisations that the user is in, and the ones that have asked them
in: they say yes or no, leave one that they are a guest of, and choose
which one to work in. It is shown to those who have more than their home.
Design: docs/design/24-organisations-and-operation.md, section 2.2.
-->
<script lang="ts">
	import { toast } from 'svelte-sonner';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session, type OwnOrganisation } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const o = $derived(t.organisations);

	let busy = $state(false);
	/** The one that is about to be left, while that is asked. */
	let leaving = $state<OwnOrganisation | null>(null);

	async function answer(one: OwnOrganisation, yes: boolean) {
		if (busy) return;
		busy = true;
		try {
			const params = { path: { organisation: one.id } };
			if (yes) await unwrap(api.POST('/account/organisations/{organisation}', { params }));
			else await unwrap(api.DELETE('/account/organisations/{organisation}', { params }));
			toast.success(yes ? o.accepted(one.name) : o.declined(one.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			busy = false;
		}
		await session.readOrganisations();
	}

	async function leave() {
		if (!leaving || busy) return;
		const one = leaving;
		busy = true;
		try {
			// What is left is not where one is: home first.
			if (one.current) await session.chooseOrganisation('');
			await unwrap(
				api.DELETE('/account/organisations/{organisation}', {
					params: { path: { organisation: one.id } }
				})
			);
			toast.success(o.left(one.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			busy = false;
			leaving = null;
		}
		await session.readOrganisations();
	}

	async function choose(one: OwnOrganisation) {
		if (busy) return;
		busy = true;
		try {
			await session.chooseOrganisation(one.short_name);
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			busy = false;
		}
	}
</script>

{#if session.organisations.length > 1}
	<section class="flex flex-col gap-3" aria-labelledby="account-organisations">
		<h2 id="account-organisations" class="text-base font-semibold">{o.title}</h2>
		<p class="max-w-3xl text-sm text-muted-foreground">{o.help}</p>
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{o.title}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{o.name}</th>
						<th scope="col" class="px-3 py-2 font-medium">{o.status}</th>
						<th scope="col" class="px-3 py-2"><span class="sr-only">{t.desk.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each session.organisations as one (one.id)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">{one.name}</th>
							<td class="px-3 py-2">
								<span class="flex flex-wrap gap-1">
									{#if one.pending}
										<Badge variant="outline">
											{one.asked_by ? o.askedBy(one.asked_by) : o.pending}
										</Badge>
									{:else}
										<Badge variant="secondary">{one.home ? o.home : o.guest}</Badge>
										{#if one.administrator}<Badge variant="secondary">{o.administrator}</Badge>{/if}
										{#if one.current}<Badge variant="outline">{o.current}</Badge>{/if}
									{/if}
									{#if one.suspended}<Badge variant="destructive">{o.suspended}</Badge>{/if}
								</span>
							</td>
							<td class="px-3 py-1.5">
								<span class="flex flex-wrap justify-end gap-2">
									{#if one.pending}
										<Button
											type="button"
											size="sm"
											disabled={busy}
											aria-label={o.acceptOf(one.name)}
											onclick={() => answer(one, true)}
										>
											{o.accept}
										</Button>
										<Button
											type="button"
											size="sm"
											variant="outline"
											disabled={busy}
											aria-label={o.declineOf(one.name)}
											onclick={() => answer(one, false)}
										>
											{o.decline}
										</Button>
									{:else}
										{#if !one.current && !one.suspended}
											<Button
												type="button"
												size="sm"
												variant="outline"
												disabled={busy}
												aria-label={o.switchToOf(one.name)}
												onclick={() => choose(one)}
											>
												{o.switchTo}
											</Button>
										{/if}
										{#if !one.home}
											<Button
												type="button"
												size="sm"
												variant="outline"
												disabled={busy}
												aria-label={o.leaveOf(one.name)}
												onclick={() => (leaving = one)}
											>
												{o.leave}
											</Button>
										{/if}
									{/if}
								</span>
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	</section>
{/if}

<Dialog.Root
	open={leaving !== null}
	onOpenChange={(open: boolean) => {
		if (!open) leaving = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{o.leaveTitle(leaving?.name ?? '')}</Dialog.Title>
			<Dialog.Description>{o.leaveBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (leaving = null)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={busy} onclick={leave}>
				{o.leave}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
