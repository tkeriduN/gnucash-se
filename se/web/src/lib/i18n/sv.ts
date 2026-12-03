// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * The Swedish texts, and through their shape the texts that every other
 * language must have: en.ts is checked against the type of this object.
 */
export const sv = {
	app: {
		name: 'GnuCash SE',
		tagline: 'Bokföring för svenska företag',
		skipToContent: 'Hoppa till innehållet',
		loading: 'Läser in …',
		notifications: 'Besked',
		source: 'Källkod',
		notices: 'Tredjepartsprogram och licenser',
		license: 'Fri programvara under AGPL-3.0-or-later'
	},
	nav: {
		main: 'Huvudmeny',
		overview: 'Översikt',
		vouchers: 'Verifikationer',
		newVoucher: 'Ny verifikation',
		accounts: 'Kontoplan',
		reports: 'Rapporter',
		settings: 'Inställningar',
		components: 'Komponenter',
		toggleSidebar: 'Visa eller dölj sidofältet'
	},
	session: {
		signedInAs: 'Inloggad som',
		signOut: 'Logga ut',
		signedOut: 'Du är utloggad.',
		needsLoginTitle: 'Logga in',
		needsLogin: 'Den här webbläsaren är inte inloggad i GnuCash SE.',
		howTo: 'Kör kommandot nedan på datorn där GnuCash SE körs. Det öppnar webbklienten, inloggad.',
		howToPrint:
			'Finns ingen skärm där skriver kommandot i stället ut en adress. Öppna den här i webbläsaren inom fem minuter.',
		endedTitle: 'Sessionen är slut',
		ended:
			'Servern har startats om eller sessionen har varit oanvänd för länge. Det du hade påbörjat finns kvar här i webbläsaren.',
		codeInvalidTitle: 'Koden gäller inte',
		codeInvalid:
			'Adressens engångskod är redan använd eller för gammal. Begär en ny med kommandot nedan.',
		retry: 'Försök igen',
		roles: {
			administrator: 'Administratör',
			accountant: 'Redovisare',
			clerk: 'Registrerare',
			reader: 'Läsare'
		}
	},
	company: {
		loadingTitle: 'Företaget läses in',
		loading: 'Servern läser in bokföringen. Det kan ta en stund för en stor bok.',
		reloadTitle: 'Servern behöver startas om',
		reload: 'Bokföringen måste läsas in på nytt innan arbetet kan fortsätta.',
		organisationNumber: 'Organisationsnummer',
		currency: 'Valuta',
		fiscalYearStart: 'Räkenskapsåret börjar',
		postedThrough: 'Bokfört till och med',
		nothingPosted: 'Inget är bokfört än',
		defaultSeries: 'Verifikationsserie'
	},
	theme: {
		label: 'Utseende',
		system: 'Följ systemet',
		systemNow: (current: string) => `Följ systemet (${current} just nu)`,
		light: 'Ljust',
		dark: 'Mörkt'
	},
	language: {
		label: 'Språk',
		sv: 'Svenska',
		en: 'English'
	},
	palette: {
		open: 'Sök eller gå till …',
		title: 'Kommandon',
		description: 'Sök en vy eller en åtgärd.',
		placeholder: 'Skriv för att söka …',
		empty: 'Ingenting matchar.',
		goTo: 'Gå till',
		actions: 'Åtgärder',
		shortcuts: 'Tangentbordet'
	},
	shortcuts: {
		title: 'Tangentbordet',
		description: 'Allt i GnuCash SE går att göra utan mus.',
		openPalette: 'Öppna kommandopaletten',
		toggleSidebar: 'Visa eller dölj sidofältet',
		showShortcuts: 'Visa den här hjälpen',
		closeDialog: 'Stäng en ruta',
		nextField: 'Nästa fält',
		previousField: 'Föregående fält'
	},
	common: {
		save: 'Spara',
		cancel: 'Avbryt',
		close: 'Stäng',
		remove: 'Ta bort',
		add: 'Lägg till',
		edit: 'Ändra',
		search: 'Sök',
		yes: 'Ja',
		no: 'Nej',
		comingSoon: 'Den här vyn byggs i nästa delsteg.',
		debit: 'Debet',
		credit: 'Kredit',
		account: 'Konto',
		name: 'Benämning',
		date: 'Datum',
		text: 'Text',
		amount: 'Belopp',
		balance: 'Saldo',
		difference: 'Differens'
	},
	showcase: {
		title: 'Komponenter',
		intro:
			'Designsystemets delar, som de ser ut i det här temat och på det här språket. Byt tema och språk uppe till höger.',
		colours: 'Färger',
		typography: 'Typografi',
		buttons: 'Knappar',
		forms: 'Formulär',
		feedback: 'Besked',
		overlays: 'Rutor och menyer',
		tables: 'Tabeller',
		navigation: 'Navigering',
		keyboard: 'Tangenter',
		sampleHeading: 'Verifikation A 12',
		sampleBody:
			'Hyra januari, bokförd 2026-01-31. Siffror står i tabellsiffror så att kolumnerna hamnar rakt: 12 000,00 och 1 150,50.',
		sampleHelp: 'Hjälptext under ett fält.',
		sampleError: 'Debet och kredit är inte lika.',
		samplePlaceholder: 'Skriv här …',
		sampleToast: 'Verifikationen sparades.',
		sampleDialogTitle: 'Bokför till och med 2026-01-31?',
		sampleDialogBody: 'Tre verifikationer bokförs. Det går inte att ångra.',
		primary: 'Primär',
		secondary: 'Sekundär',
		outline: 'Kontur',
		ghost: 'Diskret',
		destructive: 'Farlig',
		link: 'Länk',
		disabled: 'Avstängd',
		openDialog: 'Öppna en ruta',
		openMenu: 'Öppna en meny',
		showToast: 'Visa ett besked',
		tooltip: 'En förklaring som visas vid fokus eller pekare',
		posted: 'Bokförd',
		draft: 'Preliminär',
		locked: 'Låst period',
		infoTitle: 'Bra att veta',
		infoBody: 'En bokförd verifikation kan inte ändras, bara rättas.',
		errorTitle: 'Det gick inte',
		heading: 'Rubrik',
		body: 'Brödtext',
		small: 'Liten text',
		tabOne: 'Rader',
		tabTwo: 'Historik',
		tabTwoBody: 'Här visas verifikationens historik.',
		series: 'Serie',
		seriesA: 'A – Verifikationer',
		seriesB: 'B – Bank',
		placeholderAccount: 'Rubrikkonto',
		hidden: 'Dolt konto',
		sumRow: 'Summa'
	},
	/** The server's refusals, by their stable code. */
	errors: {
		unknown: 'Något gick fel.',
		network: 'Servern svarar inte. Kontrollera att GnuCash SE är igång.',
		'request.invalid': 'Begäran gick inte att tolka.',
		'request.host': 'Begäran är inte ställd till den här servern.',
		'request.origin': 'Begäran kommer inte från GnuCash SE:s egen sida.',
		'request.too-large': 'Det som skickades är för stort.',
		'request.media-type': 'Servern tar bara emot JSON.',
		'cursor.invalid': 'Listan har ändrats; börja om från början.',
		'auth.required': 'Du är inte inloggad.',
		'auth.forbidden': 'Din roll tillåter inte det här.',
		'session.ended': 'Sessionen är slut. Logga in igen.',
		'session.code-invalid': 'Koden gäller inte längre.',
		'session.csrf': 'Sidan behöver läsas in igen innan det går att ändra något.',
		'session.unavailable': 'Den här servern tar inte emot inloggningar från webbläsare.',
		'not-found': 'Det finns ingenting på den adressen.',
		'method.not-allowed': 'Det går inte att göra så med den här adressen.',
		conflict: 'Någon annan har ändrat detta sedan du läste det. Det senaste visas nu.',
		'precondition.required': 'Ändringen måste utgå från en känd version.',
		'idempotency.key-reused': 'Samma nyckel användes för en annan begäran.',
		'reload-required': 'Servern måste läsa in bokföringen på nytt.',
		'server.busy': 'Servern har för mycket att göra just nu. Försök igen strax.',
		'storage.failed': 'Det gick inte att spara. Försök igen.',
		'storage.locked': 'Bokföringen används av ett annat program.',
		'storage.exists': 'Det finns redan något lagrat där.',
		'storage.not-found': 'Bokföringen finns inte där den borde.',
		'process.busy': 'Servern arbetar redan med ett företag.',
		'process.language-unknown': 'Språket finns inte.',
		'process.locale-missing': 'Servern saknar språket.',
		'process.timezone-unknown': 'Tidszonen finns inte.',
		'company.loading': 'Företaget läses in.',
		'company.not-found': 'Företaget finns inte här.',
		'company.name-missing': 'Företaget behöver ett namn.',
		'company.currency-missing': 'Företaget behöver en valuta.',
		'company.deferral-unknown': 'Anståndsregeln finns inte.',
		'company.language-unknown': 'Språket finns inte.',
		'company.language-mismatch': 'Servern kör ett annat språk än företagets.',
		'company.not-gnucash-se': 'Boken är inte en GnuCash SE-bok.',
		'account.not-found': 'Kontot finns inte.',
		'account.number-taken': 'Kontonumret används redan.',
		'account.in-use': 'Kontot används och kan inte tas bort.',
		'account.has-children': 'Kontot har underkonton och kan inte tas bort.',
		'account.name-missing': 'Kontot behöver ett namn.',
		'account.type-unknown': 'Kontotypen finns inte.',
		'account.parent-not-found': 'Det överordnade kontot finns inte.',
		'account.parent-invalid': 'Kontot kan inte ligga under det kontot.',
		'voucher.not-found': 'Verifikationen finns inte.',
		'voucher.unbalanced': 'Debet och kredit är inte lika.',
		'voucher.too-few-lines': 'En verifikation behöver minst två rader.',
		'voucher.zero-line': 'En rad saknar belopp.',
		'voucher.heading-account': 'Det går inte att bokföra på ett rubrikkonto.',
		'voucher.unknown-series': 'Verifikationsserien finns inte.',
		'voucher.posted': 'Verifikationen är bokförd och kan inte ändras, bara rättas.',
		'voucher.not-posted': 'Bara en bokförd verifikation kan rättas.',
		'voucher.already-corrected': 'Verifikationen är redan rättad.',
		'voucher.date-locked': 'Datumet ligger i en period som redan är bokförd.',
		'voucher.refused': 'Verifikationen godtogs inte.',
		'voucher.foreign-amount-missing': 'Beloppet i kontots valuta saknas.',
		'voucher.foreign-amount-unexpected': 'Kontot har företagets valuta; inget annat belopp behövs.',
		'voucher.foreign-amount-sign': 'Beloppen i de två valutorna har olika tecken.',
		'series.exists': 'Serien finns redan.',
		'series.not-found': 'Serien finns inte.',
		'series.code-invalid': 'Seriens kod får vara högst åtta bokstäver och siffror.',
		'series.period-type-unknown': 'Numreringssättet finns inte.',
		'lock.refused': 'Det gick inte att bokföra.',
		'correction.refused': 'Det gick inte att rätta.',
		'fiscal-year.refused': 'Räkenskapsåret godtogs inte.',
		'fiscal-year.not-found': 'Räkenskapsåret finns inte.',
		'fiscal-year.start-invalid': 'Räkenskapsårets första dag är inte ett datum.',
		'result.nothing-to-enter': 'Det finns inget resultat att föra om.',
		'result.account-invalid': 'Kontot går inte att använda för årets resultat.',
		'date.invalid': 'Datumet är inte ett datum.',
		'amount.invalid': 'Beloppet är inte ett tal.',
		'amount.too-many-decimals': 'Beloppet har för många decimaler.',
		'currency.unknown': 'Valutan finns inte.'
	}
};

/** The shape that every language has: the same keys, texts of its own. */
type Shape<T> = {
	[K in keyof T]: T[K] extends (...args: infer A) => string
		? (...args: A) => string
		: T[K] extends string
			? string
			: Shape<T[K]>;
};

export type Messages = Shape<typeof sv>;
export type ErrorCode = keyof typeof sv.errors;
