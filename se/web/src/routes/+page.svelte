<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The start: on to the company. A book host has one; behind the gateway
there will be a list to choose from here.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { ApiError } from '#lib/api/client.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let failure = $state('');

	onMount(async () => {
		try {
			const companies = await company.list();
			if (companies.length > 0)
				await goto(resolve('/c/[company]', { company: companies[0].id }), { replaceState: true });
			else failure = i18n.error('company.not-found');
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
		}
	});
</script>

<main id="main" class="flex min-h-svh items-center justify-center p-4" role="status">
	<p class="text-sm text-muted-foreground">{failure || i18n.t.app.loading}</p>
</main>
