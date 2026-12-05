<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The parts of the design system on one page, for looking at them in both
themes and both languages. It needs no books and no login.
-->
<script lang="ts">
	import InfoIcon from '@lucide/svelte/icons/info';
	import LockIcon from '@lucide/svelte/icons/lock';
	import TriangleAlertIcon from '@lucide/svelte/icons/triangle-alert';
	import { toast } from 'svelte-sonner';
	import PreferencesMenu from '#lib/components/app/preferences-menu.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Kbd, KbdGroup } from '#lib/components/ui/kbd/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Select from '#lib/components/ui/select/index.js';
	import { Separator } from '#lib/components/ui/separator/index.js';
	import { Skeleton } from '#lib/components/ui/skeleton/index.js';
	import { Switch } from '#lib/components/ui/switch/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import * as Tabs from '#lib/components/ui/tabs/index.js';
	import * as Tooltip from '#lib/components/ui/tooltip/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
	const s = $derived(t.showcase);

	const colours = [
		'background',
		'card',
		'muted',
		'secondary',
		'accent',
		'primary',
		'destructive',
		'success',
		'warning',
		'border',
		'input',
		'ring',
		'sidebar'
	];

	let series = $state('A');
	let dialogOpen = $state(false);
	const seriesLabel = $derived(series === 'A' ? s.seriesA : s.seriesB);

	const lines = [
		{ number: '5010', name: 'Lokalhyra', debit: '12 000,00', credit: '' },
		{ number: '2641', name: 'Ingående moms', debit: '3 000,00', credit: '' },
		{ number: '1930', name: 'Företagskonto', debit: '', credit: '15 000,00' }
	];
</script>

<svelte:head><title>{s.title} – {t.app.name}</title></svelte:head>

<Tooltip.Provider>
	<div class="mx-auto flex max-w-5xl flex-col gap-8 p-4 md:p-8">
		<header class="flex items-start justify-between gap-4">
			<div class="flex flex-col gap-1">
				<p class="text-sm text-muted-foreground">{t.app.name}</p>
				<h1 class="text-2xl font-semibold">{s.title}</h1>
				<p class="max-w-prose text-sm text-muted-foreground">{s.intro}</p>
			</div>
			<PreferencesMenu />
		</header>

		<main id="main" class="flex flex-col gap-8">
			<section aria-labelledby="colours" class="flex flex-col gap-3">
				<h2 id="colours" class="text-lg font-semibold">{s.colours}</h2>
				<ul class="grid grid-cols-2 gap-3 sm:grid-cols-4 lg:grid-cols-7">
					{#each colours as colour (colour)}
						<li class="flex flex-col gap-1">
							<span class="h-12 rounded-md border" style:background-color="var(--{colour})"></span>
							<code class="text-xs text-muted-foreground">{colour}</code>
						</li>
					{/each}
				</ul>
			</section>

			<section aria-labelledby="typography" class="flex flex-col gap-3">
				<h2 id="typography" class="text-lg font-semibold">{s.typography}</h2>
				<Card.Root>
					<Card.Header>
						<Card.Title>{s.sampleHeading}</Card.Title>
						<Card.Description>{s.sampleBody}</Card.Description>
					</Card.Header>
					<Card.Content class="flex flex-col gap-2">
						<p class="text-2xl font-semibold">{s.heading} 1 · 24</p>
						<p class="text-xl font-semibold">{s.heading} 2 · 20</p>
						<p class="text-lg font-semibold">{s.heading} 3 · 18</p>
						<p class="text-sm">{s.body} · 14 · åäö ÅÄÖ é ü – 0123456789</p>
						<p class="text-xs text-muted-foreground">{s.small} · 12</p>
						<p class="amount text-sm">1 234 567,89</p>
						<p class="amount text-sm">−98 765,40</p>
					</Card.Content>
				</Card.Root>
			</section>

			<section aria-labelledby="buttons" class="flex flex-col gap-3">
				<h2 id="buttons" class="text-lg font-semibold">{s.buttons}</h2>
				<div class="flex flex-wrap items-center gap-2">
					<Button>{s.primary}</Button>
					<Button variant="secondary">{s.secondary}</Button>
					<Button variant="outline">{s.outline}</Button>
					<Button variant="ghost">{s.ghost}</Button>
					<Button variant="destructive">{s.destructive}</Button>
					<Button variant="link">{s.link}</Button>
					<Button disabled>{s.disabled}</Button>
				</div>
				<div class="flex flex-wrap items-center gap-2">
					<Button size="xs">{t.common.save}</Button>
					<Button size="sm">{t.common.save}</Button>
					<Button>{t.common.save}</Button>
					<Button size="lg">{t.common.save}</Button>
					<Button size="icon" variant="outline" aria-label={s.locked}>
						<LockIcon aria-hidden="true" />
					</Button>
				</div>
			</section>

			<section aria-labelledby="forms" class="flex flex-col gap-3">
				<h2 id="forms" class="text-lg font-semibold">{s.forms}</h2>
				<div class="grid gap-4 sm:grid-cols-2">
					<div class="flex flex-col gap-1.5">
						<Label for="sample-text">{t.common.text}</Label>
						<Input
							id="sample-text"
							placeholder={s.samplePlaceholder}
							aria-describedby="sample-help"
						/>
						<p id="sample-help" class="text-xs text-muted-foreground">{s.sampleHelp}</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="sample-amount">{t.common.amount}</Label>
						<Input
							id="sample-amount"
							class="amount"
							value="12 000,0x"
							aria-invalid="true"
							aria-describedby="sample-error"
							inputmode="decimal"
						/>
						<p id="sample-error" class="text-xs text-destructive">{s.sampleError}</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="sample-date">{t.common.date}</Label>
						<Input id="sample-date" value="2026-01-31" class="w-36" />
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="sample-series">{s.series}</Label>
						<Select.Root type="single" bind:value={series}>
							<Select.Trigger id="sample-series" class="w-56">{seriesLabel}</Select.Trigger>
							<Select.Content>
								<Select.Item value="A">{s.seriesA}</Select.Item>
								<Select.Item value="B">{s.seriesB}</Select.Item>
							</Select.Content>
						</Select.Root>
					</div>
					<div class="flex items-center gap-2">
						<Checkbox id="sample-placeholder" checked />
						<Label for="sample-placeholder">{s.placeholderAccount}</Label>
					</div>
					<div class="flex items-center gap-2">
						<Switch id="sample-hidden" />
						<Label for="sample-hidden">{s.hidden}</Label>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="sample-disabled">{s.disabled}</Label>
						<Input id="sample-disabled" value="A 12" disabled />
					</div>
				</div>
			</section>

			<section aria-labelledby="feedback" class="flex flex-col gap-3">
				<h2 id="feedback" class="text-lg font-semibold">{s.feedback}</h2>
				<div class="flex flex-wrap items-center gap-2">
					<Badge>{s.posted}</Badge>
					<Badge variant="secondary">{s.draft}</Badge>
					<Badge variant="outline">{s.locked}</Badge>
					<Badge variant="destructive">{t.common.remove}</Badge>
				</div>
				<Alert.Root>
					<InfoIcon aria-hidden="true" />
					<Alert.Title>{s.infoTitle}</Alert.Title>
					<Alert.Description>{s.infoBody}</Alert.Description>
				</Alert.Root>
				<Alert.Root variant="destructive">
					<TriangleAlertIcon aria-hidden="true" />
					<Alert.Title>{s.errorTitle}</Alert.Title>
					<Alert.Description>{t.errors['voucher.unbalanced']}</Alert.Description>
				</Alert.Root>
				<div class="flex items-center gap-3">
					<Skeleton class="h-8 w-32" />
					<Skeleton class="h-8 w-64" />
				</div>
				<div>
					<Button variant="outline" onclick={() => toast.success(s.sampleToast)}>
						{s.showToast}
					</Button>
				</div>
			</section>

			<section aria-labelledby="overlays" class="flex flex-col gap-3">
				<h2 id="overlays" class="text-lg font-semibold">{s.overlays}</h2>
				<div class="flex flex-wrap items-center gap-2">
					<Button variant="outline" onclick={() => (dialogOpen = true)}>{s.openDialog}</Button>
					<Dialog.Root bind:open={dialogOpen}>
						<Dialog.Content class="sm:max-w-md">
							<Dialog.Header>
								<Dialog.Title>{s.sampleDialogTitle}</Dialog.Title>
								<Dialog.Description>{s.sampleDialogBody}</Dialog.Description>
							</Dialog.Header>
							<Dialog.Footer>
								<Button variant="outline" onclick={() => (dialogOpen = false)}>
									{t.common.cancel}
								</Button>
								<Button onclick={() => (dialogOpen = false)}>{t.common.yes}</Button>
							</Dialog.Footer>
						</Dialog.Content>
					</Dialog.Root>

					<DropdownMenu.Root>
						<DropdownMenu.Trigger>
							{#snippet child({ props })}
								<Button {...props} variant="outline">{s.openMenu}</Button>
							{/snippet}
						</DropdownMenu.Trigger>
						<DropdownMenu.Content>
							<DropdownMenu.Item>{t.common.edit}</DropdownMenu.Item>
							<DropdownMenu.Item>{t.common.add}</DropdownMenu.Item>
							<DropdownMenu.Separator />
							<DropdownMenu.Item variant="destructive">{t.common.remove}</DropdownMenu.Item>
						</DropdownMenu.Content>
					</DropdownMenu.Root>

					<Tooltip.Root>
						<Tooltip.Trigger>
							{#snippet child({ props })}
								<Button {...props} variant="ghost" size="icon" aria-label={s.tooltip}>
									<InfoIcon aria-hidden="true" />
								</Button>
							{/snippet}
						</Tooltip.Trigger>
						<Tooltip.Content>{s.tooltip}</Tooltip.Content>
					</Tooltip.Root>
				</div>
			</section>

			<section aria-labelledby="tables" class="flex flex-col gap-3">
				<h2 id="tables" class="text-lg font-semibold">{s.tables}</h2>
				<div class="rounded-lg border">
					<Table.Root>
						<Table.Caption class="sr-only">{s.sampleHeading}</Table.Caption>
						<Table.Header>
							<Table.Row>
								<Table.Head class="w-24">{t.common.account}</Table.Head>
								<Table.Head>{t.common.name}</Table.Head>
								<Table.Head class="amount w-36">{t.common.debit}</Table.Head>
								<Table.Head class="amount w-36">{t.common.credit}</Table.Head>
							</Table.Row>
						</Table.Header>
						<Table.Body>
							{#each lines as line (line.number)}
								<Table.Row>
									<Table.Cell class="font-mono">{line.number}</Table.Cell>
									<Table.Cell>{line.name}</Table.Cell>
									<Table.Cell class="amount">{line.debit}</Table.Cell>
									<Table.Cell class="amount">{line.credit}</Table.Cell>
								</Table.Row>
							{/each}
						</Table.Body>
						<Table.Footer>
							<Table.Row>
								<Table.Cell colspan={2}>{s.sumRow}</Table.Cell>
								<Table.Cell class="amount">15 000,00</Table.Cell>
								<Table.Cell class="amount">15 000,00</Table.Cell>
							</Table.Row>
						</Table.Footer>
					</Table.Root>
				</div>
			</section>

			<section aria-labelledby="navigation" class="flex flex-col gap-3">
				<h2 id="navigation" class="text-lg font-semibold">{s.navigation}</h2>
				<Tabs.Root value="lines">
					<Tabs.List>
						<Tabs.Trigger value="lines">{s.tabOne}</Tabs.Trigger>
						<Tabs.Trigger value="history">{s.tabTwo}</Tabs.Trigger>
					</Tabs.List>
					<Tabs.Content value="lines" class="text-sm">{s.sampleBody}</Tabs.Content>
					<Tabs.Content value="history" class="text-sm">{s.tabTwoBody}</Tabs.Content>
				</Tabs.Root>
				<Separator />
			</section>

			<section aria-labelledby="keyboard" class="flex flex-col gap-3">
				<h2 id="keyboard" class="text-lg font-semibold">{s.keyboard}</h2>
				<div class="flex flex-wrap items-center gap-4 text-sm">
					<span class="flex items-center gap-2">
						<KbdGroup><Kbd>Ctrl</Kbd><Kbd>K</Kbd></KbdGroup>
						{t.shortcuts.openPalette}
					</span>
					<span class="flex items-center gap-2">
						<KbdGroup><Kbd>Ctrl</Kbd><Kbd>Enter</Kbd></KbdGroup>
						{t.common.save}
					</span>
					<span class="flex items-center gap-2">
						<Kbd>Tab</Kbd>
						{t.shortcuts.nextField}
					</span>
				</div>
			</section>
		</main>
	</div>
</Tooltip.Provider>
