<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A new voucher. When it is saved the next one is begun, with the same date
and series, so that a pile of vouchers is entered without leaving the
keyboard. What is being written is kept in the browser until it is saved.

Supporting documents can be added before the voucher is saved. They are
sent at once and are then in the inbox; when the voucher is saved they are
put on it.
-->
<script lang="ts">
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import DocumentsPanel from '#lib/components/app/documents-panel.svelte';
	import QuickLine from '#lib/components/app/quick-line.svelte';
	import TemplateDialog from '#lib/components/app/template-dialog.svelte';
	import TemplatePicker from '#lib/components/app/template-picker.svelte';
	import VoucherEditor from '#lib/components/app/voucher-editor.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import type { Listed } from '#lib/documents/files.js';
	import { sameFiles, type SameFile } from '#lib/documents/same-file.js';
	import { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import { emptyDraft, emptyLine, isEmptyLine, type Draft } from '#lib/vouchers/draft.js';
	import {
		formOfDraft,
		loadTemplates,
		type Template,
		type TemplateForm
	} from '#lib/vouchers/templates.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);
	const storageKey = $derived(`gcse-draft-${params.company}`);

	let books = $state<Books | null>(null);
	let failure = $state('');
	let draft = $state<Draft>(emptyDraft(today(), ''));
	let restored = $state(false);
	/* What the form lets its owner do. */
	let editor = $state<{ save: () => Promise<boolean>; focusSave: () => Promise<void> }>();
	/** The voucher that the quick line sent off and that is not answered yet. */
	let onItsWay: Promise<boolean> | undefined;
	let templates = $state<Template[]>([]);
	let templateDialog = $state<{ openWith: (template: null, start: TemplateForm) => void }>();

	/** The templates are a help: without them vouchers are entered all the same. */
	async function readTemplates() {
		try {
			templates = await loadTemplates(params.company);
		} catch {
			templates = [];
		}
	}

	/** What was being written when the page was left, if anything was. */
	function stored(): Draft | null {
		try {
			const text = sessionStorage.getItem(storageKey);
			if (!text) return null;
			const kept = JSON.parse(text) as Draft;
			if (!Array.isArray(kept.lines) || typeof kept.date !== 'string') return null;
			const lines = kept.lines.map((line) => ({ ...emptyLine(), ...line, key: emptyLine().key }));
			const worthKeeping = kept.text?.trim() || lines.some((line) => !isEmptyLine(line));
			return worthKeeping
				? { date: kept.date, series: kept.series, text: kept.text ?? '', lines }
				: null;
		} catch {
			return null;
		}
	}

	/* Read once: a second reading would put a new, empty voucher over what
	 * had been written in the meantime. */
	let reading = false;

	async function load() {
		if (!company.info || reading) return;
		reading = true;
		try {
			const loaded = await loadBooks(company.info);
			await readTemplates();
			const kept = stored();
			draft = kept ?? emptyDraft(today(), loaded.defaultSeries);
			if (!loaded.series.some((one) => one.code === draft.series))
				draft.series = loaded.defaultSeries;
			await readDocuments();
			restored = kept !== null;
			books = loaded;
			await focusDate();
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (company.info && !books && !failure) void load();
	});

	/* Kept while it is written; gone once it is saved or cleared. */
	$effect(() => {
		if (!books) return;
		try {
			sessionStorage.setItem(storageKey, JSON.stringify(draft));
		} catch {
			// Not kept, then.
		}
	});

	/* --- Supporting documents ------------------------------------------ */

	type Document = Schemas['Document'];
	const documentsKey = $derived(`gcse-draft-documents-${params.company}`);
	let attached = $state<Document[]>([]);
	let selected = $state('');
	let same = $state<Record<string, SameFile[]>>({});
	let uploads = $state.raw<Uploads>();

	function startUploads() {
		const companyId = params.company;
		const mine = new Uploads({
			company: companyId,
			limit: () => company.server?.max_document_size,
			ondone: async (document) => {
				// Of a voucher that is saved by now: seen to by putOn().
				if (uploads !== mine) return;
				attached.push(document);
				selected = document.id;
				toast.success(t.documents.added(document.name));
				const places = await sameFiles(companyId, document);
				if (places.length > 0) same[document.id] = places;
			}
		});
		uploads = mine;
	}

	/** Those that were added before the page was left, if they are still
	 *  in the inbox. */
	async function readDocuments() {
		startUploads();
		let kept: unknown;
		try {
			kept = JSON.parse(sessionStorage.getItem(documentsKey) ?? '[]');
		} catch {
			kept = [];
		}
		if (!Array.isArray(kept)) return;
		for (const id of kept) {
			try {
				const document = await unwrap(
					api.GET('/companies/{company}/documents/{document}', {
						params: { path: { company: params.company, document: String(id) } }
					})
				);
				if (document.vouchers.length === 0) attached.push(document);
			} catch {
				// No longer there.
			}
		}
		selected = attached[0]?.id ?? '';
	}

	$effect(() => {
		if (!books) return;
		try {
			sessionStorage.setItem(documentsKey, JSON.stringify(attached.map((one) => one.id)));
		} catch {
			// Not kept, then: they are in the inbox.
		}
	});

	/** Put what was added on the voucher, also what is still being sent;
	 *  that is waited for without keeping the next voucher waiting. */
	async function putOn(voucher: string) {
		const companyId = params.company;
		const link = async (document: Document) => {
			try {
				await unwrap(
					api.PUT('/companies/{company}/vouchers/{voucher}/documents/{document}', {
						params: { path: { company: companyId, voucher, document: document.id } }
					})
				);
			} catch (error) {
				toast.error(`${t.documents.notLinked(document.name)} ${describeFailure(error).message}`);
			}
		};
		const there = attached;
		const coming = [...(uploads?.under ?? [])];
		clearDocuments();
		for (const document of there) await link(document);
		for (const upload of coming) {
			if (upload.state === 'failed') toast.error(t.documents.notLinked(upload.file.name));
			else void upload.finished.then((document) => (document ? link(document) : undefined));
		}
	}

	/** Begin without any. Those that were added are in the inbox. */
	function clearDocuments() {
		attached = [];
		selected = '';
		same = {};
		startUploads();
	}

	async function removeDocument(document: Listed) {
		const found = attached.find((one) => one.id === document.id);
		if (!found) return;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/documents/{document}', {
					params: {
						path: { company: params.company, document: found.id },
						header: { 'If-Match': `"${found.etag}"` }
					}
				})
			);
			attached = attached.filter((one) => one.id !== found.id);
			if (selected === found.id) selected = attached[0]?.id ?? '';
			toast.success(t.documents.removed(found.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
	}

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
		await putOn(voucher.id);
		toast.success(v.saved);
		// The lock may have moved; the next voucher is checked against what holds now.
		void company.open(params.company);
		await begin(voucher.date, voucher.series);
		if (fromQuickLine) document.getElementById('quick-line')?.focus();
		fromQuickLine = false;
	}
</script>

<svelte:head><title>{v.newTitle} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex flex-col gap-4 {selected ? 'max-w-[110rem]' : 'max-w-6xl'}">
	<h1 class="text-xl font-semibold">{v.newTitle}</h1>
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if !books}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		{#if restored}
			<p class="text-sm text-muted-foreground" role="status">{v.draftRestored}</p>
		{/if}
		<QuickLine
			bind:draft
			context={{ ...books.context, lockDate: company.info?.lock_date ?? '' }}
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
		<div class="@container">
			<div
				class="grid gap-6 {selected ? '@min-[68rem]:grid-cols-[minmax(0,3fr)_minmax(0,2fr)]' : ''}"
			>
				<VoucherEditor
					bind:this={editor}
					companyId={params.company}
					bind:draft
					context={{ ...books.context, lockDate: company.info?.lock_date ?? '' }}
					series={books.series}
					onsaved={saved}
				>
					{#snippet actions()}
						<Button
							type="button"
							variant="ghost"
							onclick={() => {
								clearDocuments();
								void begin(today(), books?.defaultSeries ?? '');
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
				<DocumentsPanel
					companyId={params.company}
					documents={attached}
					{uploads}
					{same}
					bind:selected
				>
					{#snippet actions(document: Listed)}
						<Button
							type="button"
							variant="ghost"
							size="icon-sm"
							title={t.common.remove}
							aria-label={t.documents.removeOne(document.name)}
							onclick={() => removeDocument(document)}
						>
							<Trash2Icon aria-hidden="true" />
						</Button>
					{/snippet}
				</DocumentsPanel>
			</div>
		</div>
		<TemplateDialog
			bind:this={templateDialog}
			companyId={params.company}
			accounts={books.context.accounts}
			series={books.series}
			onsaved={readTemplates}
		/>
	{/if}
</div>
