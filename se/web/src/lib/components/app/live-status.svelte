<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

In the frame of a company: whether what others do is shown as it is done,
and who else is here. Design: docs/design/21-real-time.md.
-->
<script lang="ts">
	import { resolve } from '$app/paths';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { initials, type Person } from '#lib/live/events.js';
	import { live } from '#lib/live/live.svelte.js';
	import { mainWindow, placeOf, type Place } from '#lib/live/places.js';

	let { companyId }: { companyId: string } = $props();

	const t = $derived(i18n.t);
	const l = $derived(t.live);
	const people = $derived(live.others);
	const shown = $derived(people.slice(0, 3));

	/* What a person is at, in words, and the address of it. */
	function doing(person: Person): { text: string; href: string } {
		const window = mainWindow(person.windows);
		const place = window ? placeOf(window.resource) : null;
		if (!window || !place) return { text: '', href: '' };
		return { text: (window.editing ? l.editing : l.viewing)[place.kind], href: address(place) };
	}

	function address(place: Place): string {
		switch (place.kind) {
			case 'voucher':
				return resolve('/c/[company]/vouchers/[voucher]', {
					company: companyId,
					voucher: place.id
				});
			case 'invoice':
				return resolve('/c/[company]/invoices/[invoice]', {
					company: companyId,
					invoice: place.id
				});
			case 'supplierInvoice':
				return resolve('/c/[company]/supplier-invoices/[invoice]', {
					company: companyId,
					invoice: place.id
				});
			case 'settings':
				return place.id === 'company'
					? resolve('/c/[company]/settings', { company: companyId })
					: resolve('/c/[company]/settings/invoices', { company: companyId });
		}
	}

	const dot = $derived(
		live.state === 'live'
			? 'bg-emerald-600 dark:bg-emerald-400'
			: live.state === 'refused'
				? 'bg-muted-foreground'
				: 'bg-amber-600 dark:bg-amber-400'
	);
</script>

{#if live.state !== 'off'}
	<DropdownMenu.Root>
		<DropdownMenu.Trigger>
			{#snippet child({ props })}
				<Button {...props} variant="ghost" size="sm" class="gap-1.5 px-2" data-live={live.state}>
					<span class="size-2 shrink-0 rounded-full {dot}" aria-hidden="true"></span>
					<span class="sr-only">{l.label}: {l.state[live.state]}.</span>
					{#if people.length > 0}
						<span class="flex -space-x-1" aria-hidden="true">
							{#each shown as person (person.user)}
								<span
									class="flex size-6 items-center justify-center rounded-full border border-background bg-secondary text-[0.65rem] font-medium text-secondary-foreground"
								>
									{initials(person.name)}
								</span>
							{/each}
						</span>
						{#if people.length > shown.length}
							<span class="text-xs text-muted-foreground" aria-hidden="true">
								+{people.length - shown.length}
							</span>
						{/if}
						<span class="sr-only">{l.others(people.length)}</span>
					{/if}
				</Button>
			{/snippet}
		</DropdownMenu.Trigger>
		<DropdownMenu.Content align="end" class="w-72">
			<DropdownMenu.Group>
				<DropdownMenu.Label>
					{l.hereNow}
					<span class="block text-xs font-normal text-muted-foreground" data-live-state>
						{l.state[live.state]}
					</span>
				</DropdownMenu.Label>
			</DropdownMenu.Group>
			<DropdownMenu.Separator />
			{#if people.length === 0}
				<p class="px-2 py-1.5 text-sm text-muted-foreground">{l.alone}</p>
			{:else}
				<DropdownMenu.Group>
					{#each people as person (person.user)}
						{@const at = doing(person)}
						{#if at.href !== ''}
							<DropdownMenu.Item>
								{#snippet child({ props })}
									<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved in doing() -->
									<a {...props} href={at.href} data-person={person.user}>
										<span class="flex min-w-0 flex-col">
											<span class="truncate">{person.name}</span>
											<span class="text-xs text-muted-foreground">{at.text}</span>
										</span>
										<span class="sr-only">. {l.goThere(person.name)}</span>
									</a>
								{/snippet}
							</DropdownMenu.Item>
						{:else}
							<p class="truncate px-2 py-1.5 text-sm" data-person={person.user}>{person.name}</p>
						{/if}
					{/each}
				</DropdownMenu.Group>
			{/if}
		</DropdownMenu.Content>
	</DropdownMenu.Root>
{/if}
