<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

One new voucher after another: the quick line, the templates and the form.
When a voucher is saved the next one is begun, with the same date and
series, so that a pile of them is entered without leaving the keyboard.
What is being written is kept in the browser until it is saved.
-->
<script lang="ts">
	import { onDestroy, onMount, tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import type { Schemas } from '#lib/api/client.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Books } from '#lib/vouchers/books.js';
	import { emptyDraft, type Draft } from '#lib/vouchers/draft.js';
	import { keepDraft, keptDraft } from '#lib/vouchers/kept-draft.js';
	import {
		formOfDraft,
		loadTemplates,
		type Template,
		type TemplateForm
	} from '#lib/vouchers/templates.js';
	import QuickLine from './quick-line.svelte';
	import TemplateDialog from './template-dialog.svelte';
	import TemplatePicker from './template-picker.svelte';
	import VoucherEditor from './voucher-editor.svelte';

	type Props = {
		companyId: string;
		books: Books;
		/** What the draft is kept under in the browser. Without it nothing is
		 *  kept: what is written belongs to something that the page shows. */
		storageKey?: string;
		/** What the first voucher begins as; an empty one of today if none. */
		start?: Draft;
		/** How a voucher is sent, when not as a voucher alone. */
		send?: (voucher: Schemas['NewVoucher']) => Promise<Schemas['Voucher']>;
		/** Whether the focus is put in the date at once; after a voucher has
		 *  been saved it always is. */
		startInDate?: boolean;
		/** A voucher is saved; the next one is begun when this is done. */
		onsaved?: (voucher: Schemas['Voucher']) => void | Promise<void>;
		/** What was written has been thrown away. */
		oncleared?: () => void;
	};
	let {
		companyId,
		books,
		storageKey,
		start,
		send,
		startInDate = true,
		onsaved,
		oncleared
	}: Props = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);
	const context = $derived({ ...books.context, lockDate: company.info?.lock_date ?? '' });

	const kept = untrack(() => (storageKey ? keptDraft(storageKey, books) : null));
	let draft = $state<Draft>(
		kept ??
			untrack(() => start) ??
			emptyDraft(
				today(),
				untrack(() => books.defaultSeries)
			)
	);
	let restored = $state(kept !== null);
	/* What the form lets its owner do. */
	let editor = $state<{ save: () => Promise<boolean>; focusSave: () => Promise<void> }>();
	/** The voucher that the quick line sent off and that is not answered yet. */
	let onItsWay: Promise<boolean> | undefined;
	let templates = $state<Template[]>([]);
	let templateDialog = $state<{ openWith: (template: null, start: TemplateForm) => void }>();

	/** The templates are a help: without them vouchers are entered all the same. */
	async function readTemplates() {
		try {
			templates = await loadTemplates(companyId);
		} catch {
			templates = [];
		}
	}

	onMount(() => {
		void readTemplates();
		if (startInDate) void focusDate();
	});

	/* Kept while it is written; gone once it is saved or cleared. */
	$effect(() => {
		if (storageKey) keepDraft(storageKey, draft);
	});

	/* The page may take the writer away when its voucher is saved. */
	let gone = false;
	onDestroy(() => (gone = true));

	/** Start in the date, with what it holds marked: typing replaces it. */
	async function focusDate() {
		await tick();
		const field = document.getElementById('voucher-date');
		field?.focus();
		if (field instanceof HTMLInputElement) field.select();
	}

	async function begin(date: string, series: string) {
		draft = emptyDraft(date, series);
		restored = false;
		await focusDate();
	}

	/* Whether the voucher that is being saved came from the quick line:
	 * the next one is then begun there too. */
	let fromQuickLine = false;

	async function saved(voucher: Schemas['Voucher']) {
		await onsaved?.(voucher);
		toast.success(v.saved);
		// The lock may have moved; the next voucher is checked against what holds now.
		void company.open(companyId);
		await tick();
		if (gone) return;
		await begin(voucher.date, voucher.series);
		if (fromQuickLine) document.getElementById('quick-line')?.focus();
		fromQuickLine = false;
	}
</script>

<div class="flex min-w-0 flex-col gap-4">
	{#if restored}
		<p class="text-sm text-muted-foreground" role="status">{v.draftRestored}</p>
	{/if}
	<QuickLine
		bind:draft
		{context}
		{templates}
		onapplied={() => {
			fromQuickLine = true;
			return editor?.focusSave();
		}}
		whenFree={async () => (onItsWay ? await onItsWay : true)}
		onsave={async () => {
			fromQuickLine = true;
			const sent = editor?.save() ?? Promise.resolve(false);
			onItsWay = sent;
			try {
				await sent;
			} finally {
				if (onItsWay === sent) onItsWay = undefined;
			}
		}}
	/>
	{#if templates.length > 0}
		<TemplatePicker
			{templates}
			bind:draft
			currency={books.context.currency}
			onapplied={(template: Template) => {
				toast.success(t.templates.applied(template.name));
				return editor?.focusSave();
			}}
		/>
	{/if}
	<VoucherEditor
		bind:this={editor}
		{companyId}
		bind:draft
		{context}
		series={books.series}
		vatPeriods={books.vatPeriods}
		{send}
		onsaved={saved}
	>
		{#snippet actions()}
			<Button
				type="button"
				variant="ghost"
				onclick={() => {
					oncleared?.();
					if (start) {
						draft = structuredClone(start);
						restored = false;
					} else void begin(today(), books.defaultSeries);
				}}
			>
				{v.clear}
			</Button>
			{#if company.can('templates.write')}
				<Button
					type="button"
					variant="ghost"
					onclick={() => templateDialog?.openWith(null, formOfDraft(draft))}
				>
					{t.templates.saveAs}
				</Button>
			{/if}
		{/snippet}
	</VoucherEditor>
	<TemplateDialog
		bind:this={templateDialog}
		{companyId}
		accounts={books.context.accounts}
		series={books.series}
		onsaved={readTemplates}
	/>
</div>
