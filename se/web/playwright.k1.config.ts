// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { defineConfig, devices } from '@playwright/test';

/**
 * The measurement of how long the web client takes to start, for
 * checkpoint K1 (docs/design/05-server-architecture.md, section 7). Not a
 * part of the tests: it is run by hand, against an optimised build and a
 * book of 50 000 vouchers that util/se/k1-measure has left:
 *
 *   FUTURE_BUILD=release GCSE_K1_BOOK=$PWD/.build/release/k1/book-full.gnucash \
 *       util/se/web-env npx playwright test -c playwright.k1.config.ts --trace off
 */
export default defineConfig({
	testDir: 'tests/k1',
	outputDir: 'test-results',
	workers: 1,
	reporter: [['list']],
	timeout: 300_000,
	expect: { timeout: 30_000 },
	use: {
		trace: 'off',
		viewport: { width: 1280, height: 800 },
		locale: 'sv-SE',
		timezoneId: 'Europe/Stockholm'
	},
	projects: [{ name: 'chromium', use: { ...devices['Desktop Chrome'] } }]
});
