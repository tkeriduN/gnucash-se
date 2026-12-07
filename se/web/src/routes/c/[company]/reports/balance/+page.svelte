<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import Statement from '#lib/components/app/statement.svelte';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();
</script>

<Statement companyId={params.company} kind="balance" />
