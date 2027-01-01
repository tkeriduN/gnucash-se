<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

One voucher. One that is not posted is changed or removed here; a posted
one is shown as it stands, since it can only be corrected: with a
correcting entry, made from here. Its supporting documents are beside it;
they can be added to a posted voucher too, but not taken from it.
-->
<script lang="ts">
	import BanIcon from '@lucide/svelte/icons/ban';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import UndoIcon from '@lucide/svelte/icons/undo-2';
	import UnlinkIcon from '@lucide/svelte/icons/unlink';
	import { toast } from 'svelte-sonner';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, ApiError, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import CorrectionDialog from '#lib/components/app/correction-dialog.svelte';
	import DocumentsPanel from '#lib/components/app/documents-panel.svelte';
	import PresenceNote from '#lib/components/app/presence-note.svelte';
	import StrikeDialog from '#lib/components/app/strike-dialog.svelte';
	import VoucherCollision from '#lib/components/app/voucher-collision.svelte';
	import VoucherEditor from '#lib/components/app/voucher-editor.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import type { Listed } from '#lib/documents/files.js';
	import { sameFiles, type SameFile } from '#lib/documents/same-file.js';
	import { Uploads } from '#lib/documents/uploads.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import { formatAmount, fromApi, zero } from '#lib/money.js';
	import { periodName } from '#lib/vat/periods.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import { collision, onTop, type Collision } from '#lib/vouchers/collision.js';
	import { emptyDraft, fromVoucher, objectText, type Draft } from '#lib/vouchers/draft.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);
	const list = $derived(resolve('/c/[company]/vouchers', { company: params.company }));
	const mayWrite = $derived(company.can('vouchers.write'));
	const mayCorrect = $derived(company.can('posting.correct'));
	const l = $derived(t.live);

	type Voucher = Schemas['Voucher'];
	let voucher = $state<Voucher | null>(null);
	/* The vouchers this one points at: the one it corrects, the one that
	 * corrects it and the one it replaces. */
	let related = $state<Record<string, Voucher>>({});
	let books = $state<Books | null>(null);
	let draft = $state<Draft>(emptyDraft('', ''));
	/* What the form was opened with: what is changed here is what differs
	 * from it. */
	let base: Draft = emptyDraft('', '');
	let failure = $state('');
	let loadedFor = '';

	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const title = $derived(
		voucher?.posted
			? v.viewTitle(voucher.voucher ?? '')
			: mayWrite && !voucher?.of
				? v.editTitle
				: v.viewTitle('')
	);

	const read = (id: string) =>
		unwrap(
			api.GET('/companies/{company}/vouchers/{voucher}', {
				params: { path: { company: params.company, voucher: id } }
			})
		);

	async function load(id: string) {
		if (!company.info) return;
		try {
			const [found, loaded] = await Promise.all([read(id), loadBooks(company.info)]);
			const others = [found.corrects, found.corrected_by, found.replaces].filter(
				(other): other is string => !!other
			);
			related = Object.fromEntries((await Promise.all(others.map(read))).map((v) => [v.id, v]));
			draft = fromVoucher(found);
			base = fromVoucher(found);
			clash = null;
			books = loaded;
			voucher = found;
			failure = '';
			if (selected === '' || !found.documents?.some((one) => one.id === selected))
				selected = found.documents?.find((one) => !one.struck)?.id ?? '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (company.info && loadedFor !== params.voucher) {
			loadedFor = params.voucher;
			gone = null;
			clash = null;
			same = {};
			selected = '';
			uploads = uploadsTo(params.company, params.voucher);
			void load(params.voucher);
		}
	});

	/* --- What others do to it meanwhile -------------------------------- */

	/* It can be changed here: what is written may be lost to somebody else. */
	const changing = $derived(!!voucher && !voucher.posted && !voucher.of && mayWrite);

	/* Somebody else saved it while it was being changed here, and both
	 * changed something: shown until one of the two is chosen. */
	let clash = $state<{ who: string; theirs: Draft; now: Voucher; found: Collision } | null>(null);
	/* It was removed or posted while it was being changed here. */
	let gone = $state<{ what: 'removed' | 'posted'; who: string; asNew?: boolean } | null>(null);

	const whoOf = (by: readonly string[]) => live.who(by);

	follow(
		() => (voucher && !gone ? [`vouchers/${voucher.id}`, 'lock'] : []),
		(by) => check(by)
	);

	/**
	 * Something has happened to the voucher: hold what is stored now against
	 * what is here. True if what the form says can be saved as it is.
	 */
	async function check(by: readonly string[]): Promise<boolean> {
		const at = voucher;
		if (!at || gone) return false;
		const was = changing;
		let now: Voucher;
		try {
			now = await read(at.id);
		} catch (error) {
			if (voucher?.id !== at.id) return false;
			if (error instanceof ApiError && error.status === 404) {
				clash = null;
				if (was) gone = { what: 'removed', who: whoOf(by) };
				else failure = describeFailure(error).message;
			}
			return false;
		}
		if (voucher?.id !== at.id) return false;
		if (!was) {
			// Nothing is written here: what is stored now is shown.
			if (now.etag !== at.etag) await load(at.id);
			return false;
		}
		if (now.posted || now.of) {
			clash = null;
			gone = { what: 'posted', who: whoOf(by) };
			await load(at.id);
			return false;
		}
		const theirs = fromVoucher(now);
		const found = collision(base, draft, theirs);
		if (found.theirs.length === 0) {
			// Its documents, at most: the form is as good as it was.
			draft.etag = now.etag;
			base.etag = now.etag;
			voucher = now;
			if (clash) clash = clash.found.mine.length > 0 ? { ...clash, now, theirs, found } : null;
			return !clash;
		}
		if (found.mine.length === 0) {
			draft = theirs;
			base = fromVoucher(now);
			voucher = now;
			clash = null;
			toast.info(l.collision.taken(whoOf(by)));
			return false;
		}
		clash = { who: by.length > 0 || !clash ? whoOf(by) : clash.who, theirs, now, found };
		return false;
	}

	/* The two ways out of a clash. Neither saves anything. */
	function takeTheirs() {
		if (!clash) return;
		draft = clash.theirs;
		base = fromVoucher(clash.now);
		voucher = clash.now;
		clash = null;
	}

	function keepMine() {
		if (!clash) return;
		draft = onTop(base, draft, clash.theirs);
		base = fromVoucher(clash.now);
		voucher = clash.now;
		clash = null;
		toast.info(l.collision.kept);
	}

	/* What was written of a voucher that is no more is saved as a new one. */
	function keepAsNew() {
		if (!gone) return;
		draft.id = undefined;
		draft.etag = undefined;
		gone = { ...gone, asNew: true };
	}

	/* --- Its supporting documents -------------------------------------- */

	let selected = $state('');
	let same = $state<Record<string, SameFile[]>>({});
	let uploads = $state.raw<Uploads>();
	let strikeDialog = $state<{ openWith: (which: Listed) => void }>();

	const uploadsTo = (companyId: string, voucherId: string) =>
		new Uploads({
			company: companyId,
			voucher: voucherId,
			limit: () => company.server?.max_document_size,
			ondone: async (document) => {
				toast.success(t.documents.added(document.name));
				// The page may show another voucher by now.
				if (voucher?.id !== voucherId) return;
				const places = await sameFiles(companyId, document);
				if (places.length > 0) same[document.id] = places;
				try {
					takeDocuments(await read(voucherId));
					selected = document.id;
				} catch {
					// Shown when the page is opened the next time.
				}
			}
		});

	/** What the voucher says apart from its documents. */
	const written = (one: Voucher) =>
		JSON.stringify({ ...one, documents: undefined, etag: undefined });

	/**
	 * Show the documents that the voucher has now. They are part of what
	 * its version is made of, so the draft is given the new version, or it
	 * could not be saved; but not if someone else has changed the rest of
	 * the voucher too: that is to be found out when it is saved.
	 */
	function takeDocuments(now: Voucher) {
		if (!voucher || now.id !== voucher.id) return;
		const onlyDocuments = written(now) === written(voucher);
		if (onlyDocuments) {
			draft.etag = now.etag;
			base.etag = now.etag;
		}
		voucher = onlyDocuments ? now : { ...voucher, documents: now.documents };
	}

	async function unlink(document: Listed) {
		if (!voucher) return;
		try {
			takeDocuments(
				await unwrap(
					api.DELETE('/companies/{company}/vouchers/{voucher}/documents/{document}', {
						params: {
							path: { company: params.company, voucher: voucher.id, document: document.id }
						}
					})
				)
			);
			if (selected === document.id) selected = '';
			toast.success(t.documents.unlinked(document.name));
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
	}

	const vatPeriodName = (key: string) => {
		const period = books?.vatPeriods.find((one) => one.key === key);
		return period ? periodName(period, i18n.language) : `${key.slice(0, 4)}-${key.slice(4)}`;
	};

	const anyObjects = $derived(voucher?.lines.some((line) => line.objects?.length) ?? false);

	const pointers = $derived(
		voucher
			? (
					[
						[v.corrects, voucher.corrects],
						[v.correctedBy, voucher.corrected_by],
						[v.replaces, voucher.replaces]
					] as const
				).flatMap(([label, id]) => (id && related[id] ? [{ label, other: related[id] }] : []))
			: []
	);

	/* The reported VAT period that a correction of the voucher belongs to:
	 * the voucher's own, if it has anything that is counted in a box. */
	const vatPeriodOf = $derived.by(() => {
		if (!voucher || !books) return '';
		const of = voucher;
		const accounts = books.context.accounts;
		if (!of.lines.some((line) => accounts.get(line.account)?.vat_box)) return '';
		return (
			books.vatPeriods.find((period) =>
				of.vat_period
					? period.key === of.vat_period
					: period.start <= of.date && of.date <= period.end
			)?.key ?? ''
		);
	});

	let correctOpen = $state(false);

	async function corrected(made: Schemas['Correction']) {
		toast.success(made.replacement ? t.posting.correctedWithCopy : t.posting.corrected);
		await goto(
			resolve('/c/[company]/vouchers/[voucher]', {
				company: params.company,
				voucher: (made.replacement ?? made.correction).id
			})
		);
	}

	async function saved() {
		toast.success(v.changed);
		await goto(list);
	}

	let removeOpen = $state(false);
	let removeFailure = $state('');
	let removing = $state(false);

	async function remove() {
		if (!voucher || removing) return;
		removing = true;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/vouchers/{voucher}', {
					params: {
						path: { company: params.company, voucher: voucher.id },
						header: { 'If-Match': `"${voucher.etag}"` }
					}
				})
			);
			toast.success(v.removed);
			await goto(list);
		} catch (error) {
			const problem = describeFailure(error);
			removeFailure = problem.message;
			// Someone else changed it first: show what is there now.
			if (problem.conflict) await load(voucher.id);
		} finally {
			removing = false;
		}
	}
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex flex-col gap-4 {selected ? 'max-w-[110rem]' : 'max-w-6xl'}">
	<div class="flex flex-wrap items-center gap-3">
		<h1 class="text-xl font-semibold">{title}</h1>
		{#if voucher}
			{#if voucher.voided}
				<Badge variant="outline">{v.voided(voucher.origin?.program)}</Badge>
			{:else}
				<Badge variant={voucher.posted ? 'default' : 'secondary'}>
					{voucher.posted ? v.posted : v.draft}
				</Badge>
			{/if}
		{/if}
	</div>

	{#if voucher && !failure && !gone}
		<PresenceNote resource={`vouchers/${voucher.id}`} editing={changing} />
	{/if}
	{#if gone?.what === 'posted'}
		<Alert.Root role="alert" data-gone="posted">
			<Alert.Title>{l.collision.postedTitle}</Alert.Title>
			<Alert.Description>{l.collision.posted(gone.who)}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
		<p>
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{v.backToList}</a>
		</p>
	{:else if !voucher || !books}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="@container">
			<div
				class="grid gap-6 {selected ? '@min-[68rem]:grid-cols-[minmax(0,3fr)_minmax(0,2fr)]' : ''}"
			>
				<div class="flex min-w-0 flex-col gap-4">
					{@render whole(voucher, books)}
				</div>
				{#if !voucher.voided && gone?.what !== 'removed'}{@render papers(voucher)}{/if}
			</div>
		</div>
	{/if}
</div>

{#snippet papers(voucher: Voucher)}
	<DocumentsPanel
		companyId={params.company}
		documents={voucher.documents ?? []}
		uploads={mayWrite ? uploads : undefined}
		{same}
		bind:selected
	>
		{#snippet actions(document: Listed)}
			{#if voucher.posted && mayCorrect && !document.struck}
				<Button
					type="button"
					variant="ghost"
					size="icon-sm"
					title={t.documents.strike}
					aria-label={t.documents.strikeOne(document.name)}
					onclick={() => strikeDialog?.openWith(document)}
				>
					<BanIcon aria-hidden="true" />
				</Button>
			{:else if !voucher.posted && mayWrite}
				<Button
					type="button"
					variant="ghost"
					size="icon-sm"
					title={t.documents.unlink}
					aria-label={t.documents.unlinkOne(document.name)}
					onclick={() => unlink(document)}
				>
					<UnlinkIcon aria-hidden="true" />
				</Button>
			{/if}
		{/snippet}
	</DocumentsPanel>
{/snippet}

{#snippet whole(voucher: Voucher, books: Books)}
	{#if (voucher.posted || voucher.of || !mayWrite) && gone?.what !== 'removed'}
		{#if voucher.of}
			<p class="text-sm text-muted-foreground">{v.ofNote[voucher.of.kind]}</p>
		{:else if voucher.posted}
			<p class="text-sm text-muted-foreground">
				{voucher.voided ? v.voidedNote : v.postedNote}
			</p>
		{/if}
		<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
			<dt class="text-muted-foreground">{v.date}</dt>
			<dd class="font-mono">{voucher.date}</dd>
			<dt class="text-muted-foreground">{v.series}</dt>
			<dd>{voucher.series}</dd>
			{#if voucher.text}
				<dt class="text-muted-foreground">{v.text}</dt>
				<dd>{voucher.text}</dd>
			{/if}
			<dt class="text-muted-foreground">{v.entered}</dt>
			<dd class="font-mono">{localMoment(voucher.entered_at)}</dd>
			{@render pointing()}
		</dl>
		{#if !voucher.voided}{@render lines(voucher)}{/if}
		<div class="flex flex-wrap items-center gap-4">
			{#if voucher.posted && !voucher.voided && mayCorrect && !voucher.corrected_by && !voucher.of}
				<Button type="button" variant="outline" onclick={() => (correctOpen = true)}>
					<UndoIcon aria-hidden="true" />
					{t.posting.correct}
				</Button>
			{/if}
			<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{v.backToList}</a>
		</div>
	{:else}
		{#if pointers.length > 0 || voucher.reason || voucher.origin}
			<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
				{@render pointing()}
			</dl>
		{/if}
		{#if gone?.what === 'removed' && gone.asNew}
			<p class="text-sm text-muted-foreground" role="status">{l.collision.asNew}</p>
		{:else if gone?.what === 'removed'}
			<Alert.Root role="alert" data-gone="removed">
				<Alert.Title>{l.collision.removedTitle}</Alert.Title>
				<Alert.Description class="flex flex-col gap-3">
					<p>{l.collision.removed(gone.who)}</p>
					<div class="flex flex-wrap gap-3">
						<Button type="button" variant="outline" onclick={keepAsNew}>
							{l.collision.keepAsNew}
						</Button>
						<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
						<Button variant="outline" href={list}>{l.collision.leave}</Button>
					</div>
				</Alert.Description>
			</Alert.Root>
		{:else if clash}
			<VoucherCollision
				who={clash.who}
				found={clash.found}
				mine={draft}
				theirs={clash.theirs}
				context={books.context}
				vatPeriods={books.vatPeriods}
				ontheirs={takeTheirs}
				onmine={keepMine}
			/>
		{/if}
		<VoucherEditor
			companyId={params.company}
			bind:draft
			context={books.context}
			series={books.series}
			vatPeriods={books.vatPeriods}
			onsaved={saved}
			onconflict={() => check([])}
		>
			{#snippet actions()}
				{#if draft.id && !gone}
					<Button
						type="button"
						variant="destructive"
						onclick={() => {
							removeFailure = '';
							removeOpen = true;
						}}
					>
						<Trash2Icon aria-hidden="true" />
						{v.remove}
					</Button>
				{/if}
			{/snippet}
		</VoucherEditor>
	{/if}
{/snippet}

{#snippet lines(voucher: Voucher)}
	<div class="overflow-x-auto rounded-lg border">
		<Table.Root>
			<Table.Caption class="sr-only">{v.linesCaption}</Table.Caption>
			<Table.Header>
				<Table.Row>
					<Table.Head scope="col" class="w-24">{v.account}</Table.Head>
					<Table.Head scope="col">{v.accountName}</Table.Head>
					<Table.Head scope="col" class="amount w-36">{t.common.debit}</Table.Head>
					<Table.Head scope="col" class="amount w-36">{t.common.credit}</Table.Head>
					<Table.Head scope="col">{v.lineText}</Table.Head>
					{#if anyObjects}<Table.Head scope="col">{t.sie.objects}</Table.Head>{/if}
				</Table.Row>
			</Table.Header>
			<Table.Body>
				{#each voucher.lines as line, index (index)}
					{@const amount = fromApi(line.amount)}
					<Table.Row>
						<Table.Cell class="font-mono">{line.account_number}</Table.Cell>
						<Table.Cell>{line.account_name}</Table.Cell>
						<Table.Cell class="amount">{amount > zero ? show(amount) : ''}</Table.Cell>
						<Table.Cell class="amount">{amount < zero ? show(-amount) : ''}</Table.Cell>
						<Table.Cell>{line.text ?? ''}</Table.Cell>
						{#if anyObjects}
							<Table.Cell>
								{#each line.objects ?? [] as object, index (index)}
									<div>{objectText(object)}</div>
								{/each}
							</Table.Cell>
						{/if}
					</Table.Row>
				{/each}
			</Table.Body>
		</Table.Root>
	</div>
{/snippet}

{#snippet pointing()}
	{#if voucher}
		{#if voucher.of}
			<dt class="text-muted-foreground">{v.of[voucher.of.kind]}</dt>
			<dd>
				{#if voucher.of.kind === 'cash-closing'}
					<a
						class="text-primary underline underline-offset-4"
						href={resolve('/c/[company]/fiscal-years', { company: params.company })}
					>
						{t.fiscalYears.title}
					</a>
				{:else if voucher.of.kind !== 'payment'}
					<a
						class="text-primary underline underline-offset-4"
						href={resolve(
							voucher.of.kind === 'invoice'
								? '/c/[company]/invoices/[invoice]'
								: '/c/[company]/supplier-invoices/[invoice]',
							{ company: params.company, invoice: voucher.of.id }
						)}
					>
						{voucher.of.number || t.invoices.showInvoice}
					</a>
				{:else}
					<a
						class="text-primary underline underline-offset-4"
						href={resolve('/c/[company]/payments', { company: params.company })}
					>
						{t.payments.title}
					</a>
				{/if}
			</dd>
		{/if}
		{#each pointers as { label, other } (label)}
			<dt class="text-muted-foreground">{label}</dt>
			<dd>
				<a
					class="text-primary underline underline-offset-4"
					href={resolve('/c/[company]/vouchers/[voucher]', {
						company: params.company,
						voucher: other.id
					})}
				>
					{other.voucher ?? t.posting.unposted}, {other.date}
				</a>
			</dd>
		{/each}
		{#each [[t.vat.belongsTo, voucher.vat_period], [t.vat.movesVatOf, voucher.vat_transfer]] as const as [label, key] (label)}
			{#if key}
				<dt class="text-muted-foreground">{label}</dt>
				<dd>
					<a
						class="text-primary underline underline-offset-4"
						href={resolve('/c/[company]/vat/[period]', { company: params.company, period: key })}
					>
						{vatPeriodName(key)}
					</a>
				</dd>
			{/if}
		{/each}
		{#if voucher.origin}
			<dt class="text-muted-foreground">{t.sie.origin.import}</dt>
			<dd>
				<a
					class="text-primary underline underline-offset-4"
					href={resolve('/c/[company]/sie', { company: params.company })}
				>
					{t.sie.origin.importNumber(voucher.origin.import)}
				</a>
				{voucher.origin.program ? `(${voucher.origin.program})` : ''}
			</dd>
			{#if voucher.origin.voucher}
				<dt class="text-muted-foreground">{t.sie.origin.voucher}</dt>
				<dd>
					{voucher.origin.voucher.startsWith('#')
						? `${voucher.origin.voucher} (${t.sie.origin.balances})`
						: voucher.origin.voucher}
				</dd>
			{/if}
			{#if voucher.origin.entered}
				<dt class="text-muted-foreground">{t.sie.origin.entered}</dt>
				<dd class="font-mono">{voucher.origin.entered}</dd>
			{/if}
			{#if voucher.origin.signature}
				<dt class="text-muted-foreground">{t.sie.origin.enteredBy}</dt>
				<dd>{voucher.origin.signature}</dd>
			{/if}
		{/if}
		{#if voucher.reason}
			<dt class="text-muted-foreground">{t.posting.reason}</dt>
			<dd>{voucher.reason}</dd>
		{/if}
		{#if voucher.signature}
			<dt class="text-muted-foreground">{t.posting.signature}</dt>
			<dd>{voucher.signature}</dd>
		{/if}
	{/if}
{/snippet}

{#if voucher?.posted && !voucher.voided}
	<StrikeDialog
		bind:this={strikeDialog}
		companyId={params.company}
		voucherId={voucher.id}
		onstruck={(now: Voucher) => {
			takeDocuments(now);
			toast.success(t.documents.struckDone);
		}}
	/>
	<CorrectionDialog
		bind:open={correctOpen}
		companyId={params.company}
		{voucher}
		vatPeriods={books?.vatPeriods}
		suggestedVatPeriod={vatPeriodOf}
		oncorrected={corrected}
	/>
{/if}

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{v.removeTitle}</Dialog.Title>
			<Dialog.Description>{v.removeBody}</Dialog.Description>
		</Dialog.Header>
		{#if removeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{removeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removeOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={removing} onclick={remove}>
				{t.common.remove}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
