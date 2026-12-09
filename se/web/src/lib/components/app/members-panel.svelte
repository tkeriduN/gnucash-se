<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Who has which role in a company, for the company's administrator and for
an administrator of the organisation: give a role, change it, take it
away. And what the log has about the company.
-->
<script lang="ts">
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import LogTable from './log-table.svelte';
	import NativeSelect from './native-select.svelte';

	let { companyId }: { companyId: string } = $props();

	type Role = Schemas['Member']['role'];
	const roles: Role[] = ['administrator', 'accountant', 'clerk', 'reader'];

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	let members = $state<Schemas['Member'][] | null>(null);
	let log = $state<Schemas['AuditEntry'][]>([]);
	let failure = $state('');
	let username = $state('');
	let role = $state<Role>('reader');
	let addFailure = $state('');
	let busy = $state(false);

	async function load() {
		try {
			const [readMembers, readLog] = await Promise.all([
				unwrap(
					api.GET('/companies/{company}/members', { params: { path: { company: companyId } } })
				),
				unwrap(api.GET('/audit-log', { params: { query: { company: companyId, limit: 20 } } }))
			]);
			members = readMembers.items;
			log = readLog.items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		void companyId;
		untrack(() => void load());
	});

	async function set(name: string, to: Role): Promise<boolean> {
		try {
			await unwrap(
				api.PUT('/companies/{company}/members/{username}', {
					params: { path: { company: companyId, username: name } },
					body: { role: to }
				})
			);
			toast.success(d.memberSet);
			await load();
			return true;
		} catch (error) {
			addFailure = describeFailure(error).message;
			await load();
			return false;
		}
	}

	async function add(event: SubmitEvent) {
		event.preventDefault();
		if (busy || !username.trim()) return;
		busy = true;
		addFailure = '';
		if (await set(username.trim().toLowerCase(), role)) username = '';
		busy = false;
	}

	async function remove(name: string) {
		addFailure = '';
		try {
			await unwrap(
				api.DELETE('/companies/{company}/members/{username}', {
					params: { path: { company: companyId, username: name } }
				})
			);
			toast.success(d.memberRemoved);
		} catch (error) {
			addFailure = describeFailure(error).message;
		}
		await load();
	}
</script>

{#if failure}
	<Alert.Root variant="destructive" role="alert">
		<Alert.Title>{d.loadFailed}</Alert.Title>
		<Alert.Description>{failure}</Alert.Description>
	</Alert.Root>
{:else if members === null}
	<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
{:else}
	<div class="flex flex-col gap-8">
		<section class="flex flex-col gap-3" aria-labelledby="members-list">
			<h2 id="members-list" class="sr-only">{d.membersTitle}</h2>
			<p class="text-sm text-muted-foreground">{d.membersHelp}</p>
			<div class="overflow-x-auto rounded-lg border">
				<table class="w-full text-sm">
					<caption class="sr-only">{d.membersTitle}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-3 py-2 font-medium">{d.username}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.displayName}</th>
							<th scope="col" class="w-48 px-3 py-2 font-medium">{d.role}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.memberSince}</th>
							<th scope="col" class="w-12 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
						</tr>
					</thead>
					<tbody>
						{#each members as member (member.username)}
							<tr class="border-b last:border-b-0">
								<th scope="row" class="px-3 py-2 text-left font-medium">{member.username}</th>
								<td class="px-3 py-2">{member.display_name}</td>
								<td class="px-3 py-1.5">
									<NativeSelect
										aria-label={d.roleOf(member.username)}
										value={member.role}
										onchange={(event: Event & { currentTarget: HTMLSelectElement }) =>
											set(member.username, event.currentTarget.value as Role)}
									>
										{#each roles as one (one)}
											<option value={one}>{t.session.roles[one]}</option>
										{/each}
									</NativeSelect>
								</td>
								<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
									{localMoment(member.created_at)}
								</td>
								<td class="px-3 py-1.5">
									<Button
										type="button"
										variant="ghost"
										size="icon"
										aria-label={d.removeMember(member.username)}
										title={d.removeMember(member.username)}
										onclick={() => remove(member.username)}
									>
										<Trash2Icon aria-hidden="true" />
									</Button>
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
		</section>

		<section class="flex flex-col gap-3" aria-labelledby="members-add">
			<h2 id="members-add" class="text-base font-semibold">{d.addMember}</h2>
			<form class="flex flex-wrap items-end gap-3" novalidate onsubmit={add}>
				<div class="flex flex-col gap-1.5">
					<Label for="member-username">{d.username}</Label>
					<Input
						id="member-username"
						name="member-username"
						class="w-56"
						required
						maxlength={64}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						aria-describedby="member-username-help"
						bind:value={username}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="member-role">{d.role}</Label>
					<NativeSelect id="member-role" name="member-role" class="w-44" bind:value={role}>
						{#each roles as one (one)}
							<option value={one}>{t.session.roles[one]}</option>
						{/each}
					</NativeSelect>
				</div>
				<Button type="submit" disabled={busy}>{t.common.add}</Button>
			</form>
			<p id="member-username-help" class="text-sm text-muted-foreground">
				{d.memberUsernameHelp}
			</p>
			{#if addFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{addFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</section>

		<section class="flex flex-col gap-3" aria-labelledby="members-log">
			<h2 id="members-log" class="text-base font-semibold">{d.companyLogTitle}</h2>
			<LogTable entries={log} caption={d.companyLogTitle} companies={null} />
		</section>
	</div>
{/if}
