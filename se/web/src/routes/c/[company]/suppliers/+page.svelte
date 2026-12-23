<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import PartyRegister from '#lib/components/app/party-register.svelte';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();
</script>

<PartyRegister companyId={params.company} kind="supplier" />
