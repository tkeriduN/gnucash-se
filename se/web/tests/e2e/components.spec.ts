// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

/* The design system in both themes and both languages: checked for what a
 * machine can find, and pictured for people to look at. */
for (const scheme of ['light', 'dark'] as const)
	for (const language of ['sv', 'en'] as const)
		test(`the components, ${language} and ${scheme}`, async ({ page }) => {
			await page.emulateMedia({ colorScheme: scheme });
			await page.addInitScript((chosen) => localStorage.setItem('gcse-language', chosen), language);
			await page.goto('/dev/components');
			await expect(
				page.getByRole('heading', {
					level: 1,
					name: language === 'sv' ? 'Komponenter' : 'Components'
				})
			).toBeVisible();
			await expect(page.locator('html')).toHaveAttribute('lang', language);
			await document_fonts_ready(page);
			await expectAccessible(page);
			await picture(page, `components-${language}-${scheme}`);

			// A dialog opens, holds the focus, and gives it back.
			const opener = page.getByRole('button', {
				name: language === 'sv' ? 'Öppna en ruta' : 'Open a dialog'
			});
			await opener.focus();
			await page.keyboard.press('Enter');
			const dialog = page.getByRole('dialog');
			await expect(dialog).toBeVisible();
			await expectAccessible(page);
			await page.keyboard.press('Escape');
			await expect(dialog).toBeHidden();
			await expect(opener).toBeFocused();
		});

async function document_fonts_ready(page: import('@playwright/test').Page) {
	await page.evaluate(() => document.fonts.ready);
}
