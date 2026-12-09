// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { defineConfig, devices } from '@playwright/test';

/**
 * Takes the pictures that the README shows (docs/images/). Not a part of
 * the tests: it is run by hand when the interface has changed, against a
 * built client and a built gateway:
 *
 *   (cd se/web && npm run build)
 *   util/se/web-env npx playwright test -c playwright.readme.config.ts --trace off
 */
export default defineConfig({
	testDir: 'tests/readme',
	outputDir: 'test-results',
	workers: 1,
	reporter: [['list']],
	timeout: 300_000,
	expect: { timeout: 30_000 },
	use: {
		trace: 'off',
		viewport: { width: 1280, height: 800 },
		deviceScaleFactor: 2,
		locale: 'en-GB',
		timezoneId: 'Europe/Stockholm'
	},
	projects: [{ name: 'chromium', use: { ...devices['Desktop Chrome'], deviceScaleFactor: 2 } }]
});
