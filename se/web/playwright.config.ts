// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { defineConfig, devices } from '@playwright/test';

/**
 * The web client in a browser, against a real book host: every test file
 * starts a gcse-server of its own with a new company and the built client
 * (tests/e2e/bookhost.ts). Build first: npm run build.
 */

// The book hosts check their registers against the books at every answer,
// and end if the two differ (se/core/gcse-core.cpp).
process.env.GCSE_CHECK_REGISTERS ??= '1';
// What the tests call today is what it is in the browser and at the server.
process.env.TZ = 'Europe/Stockholm';

export default defineConfig({
	testDir: 'tests/e2e',
	outputDir: 'test-results',
	fullyParallel: false,
	workers: 2,
	forbidOnly: !!process.env.CI,
	retries: 0,
	reporter: [['list']],
	timeout: 30_000,
	expect: { timeout: 5_000 },
	use: {
		trace: 'off',
		actionTimeout: 5_000,
		screenshot: 'only-on-failure',
		viewport: { width: 1280, height: 800 },
		locale: 'sv-SE',
		timezoneId: 'Europe/Stockholm'
	},
	projects: [
		{
			name: 'chromium',
			use: {
				...devices['Desktop Chrome'],
				// Pictures for people to look at are taken sharper: GCSE_PICTURE_SCALE=2.
				deviceScaleFactor: Number(process.env.GCSE_PICTURE_SCALE ?? 1)
			}
		}
	]
});
