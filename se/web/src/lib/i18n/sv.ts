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
		documents: 'Underlag',
		newVoucher: 'Ny verifikation',
		accounts: 'Kontoplan',
		templates: 'Konteringsmallar',
		posting: 'Bokför',
		invoices: 'Fakturor',
		payments: 'Betalningar',
		reminders: 'Påminnelser',
		houseWork: 'ROT och RUT',
		customers: 'Kunder',
		articles: 'Artiklar',
		receivables: 'Kundreskontra',
		supplierInvoices: 'Leverantörsfakturor',
		toPay: 'Att betala',
		suppliers: 'Leverantörer',
		payables: 'Leverantörsreskontra',
		ledger: 'Huvudbok',
		trialBalance: 'Saldobalans',
		balanceReport: 'Balansrapport',
		resultReport: 'Resultatrapport',
		vat: 'Moms',
		sru: 'Deklaration',
		journal: 'Grundbok',
		history: 'Behandlingshistorik',
		fiscalYears: 'Räkenskapsår',
		bank: 'Bank',
		sie: 'SIE-import',
		sieExport: 'SIE-export',
		systemDocumentation: 'Systemdokumentation',
		sent: 'Skickat',
		groups: {
			books: 'Bokföring',
			sales: 'Försäljning',
			purchases: 'Inköp',
			reports: 'Rapporter',
			registers: 'Register',
			system: 'System'
		},
		reports: 'Rapporter',
		settings: 'Inställningar',
		components: 'Komponenter',
		toggleSidebar: 'Visa eller dölj sidofältet'
	},
	live: {
		label: 'Samtidigt arbete',
		state: {
			off: 'Inget företag är öppet',
			connecting: 'Ansluter …',
			live: 'Det andra gör visas direkt',
			away: 'Förbindelsen bröts. Ansluter igen …',
			refused: 'Det andra gör visas inte direkt just nu. Läs om sidan för att se det.'
		},
		others: (count: number) => (count === 1 ? '1 annan är inne' : `${count} andra är inne`),
		alone: 'Ingen annan är inne i företaget just nu.',
		hereNow: 'Inne i företaget nu',
		and: (names: string[]) =>
			names.length <= 1
				? (names[0] ?? '')
				: `${names.slice(0, -1).join(', ')} och ${names[names.length - 1]}`,
		viewing: {
			voucher: 'Tittar på en verifikation',
			invoice: 'Tittar på en kundfaktura',
			supplierInvoice: 'Tittar på en leverantörsfaktura',
			settings: 'Tittar på inställningarna'
		},
		editing: {
			voucher: 'Ändrar en verifikation',
			invoice: 'Ändrar en kundfaktura',
			supplierInvoice: 'Ändrar en leverantörsfaktura',
			settings: 'Ändrar inställningarna'
		},
		goThere: (name: string) => `Gå dit där ${name} är`,
		alsoOpen: (names: string) => `${names} har också det här öppet.`,
		alsoEditing: (names: string) =>
			`${names} ändrar det här just nu. Sparar ni båda får den som sparar sist välja hur ändringarna ska gå ihop.`,
		ownOther: 'Du har det här öppet i ett annat fönster också.',
		ownOtherEditing: 'Du ändrar det här i ett annat fönster också.',
		somebody: 'Någon annan',
		you: 'Du (i ett annat fönster)',
		changedElsewhere: (who: string) =>
			`${who} har ändrat det här sedan du öppnade det. Det som står här är inte längre det som är sparat. Läser du om försvinner det du har ändrat.`,
		keptOnTop: (who: string) =>
			`${who} ändrade företagets uppgifter. Det du har ändrat här ligger kvar ovanpå.`,
		changedList: 'Listan har ändrats sedan den lästes.',
		readAgain: 'Läs om',
		collision: {
			title: (who: string) => `${who} har ändrat verifikationen`,
			taken: (who: string) => `${who} ändrade verifikationen. Den nya versionen visas.`,
			intro:
				'Det som är sparat är inte längre det du började från. Välj vad som ska gälla innan du sparar.',
			part: 'Del',
			theirs: 'Sparat nu',
			mine: 'Hos dig',
			parts: {
				date: 'Datum',
				series: 'Serie',
				text: 'Text',
				vatPeriod: 'Momsperiod',
				lines: 'Rader'
			},
			untouched: 'Inte ändrat här',
			noLines: 'Inga rader',
			takeTheirs: 'Använd det som är sparat',
			takeTheirsHelp: 'Det du har ändrat här försvinner.',
			keepMine: 'Lägg mina ändringar ovanpå',
			keepMineHelp:
				'Det som bara den andra har ändrat behålls. Där ni har ändrat samma sak gäller din version. Inget sparas förrän du trycker på Spara.',
			kept: 'Dina ändringar ligger ovanpå den sparade versionen. Kontrollera och spara.',
			removedTitle: 'Verifikationen har tagits bort',
			removed: (who: string) =>
				`${who} tog bort verifikationen medan du hade den öppen. Det du har skrivit finns kvar här.`,
			asNew: 'Det här sparas som en ny verifikation.',
			keepAsNew: 'Spara som en ny verifikation',
			leave: 'Lämna sidan',
			postedTitle: 'Verifikationen har bokförts',
			posted: (who: string) =>
				`${who} bokförde verifikationen medan du hade den öppen. Den kan inte längre ändras, bara rättas.`
		}
	},
	session: {
		signIn: 'Logga in',
		username: 'Användarnamn',
		password: 'Lösenord',
		showPassword: 'Visa lösenordet',
		forgotten: 'Har du glömt lösenordet? Be en administratör om en länk för att välja ett nytt.',
		passwordChosen: 'Lösenordet är sparat. Logga in med det.',
		choosePasswordTitle: 'Välj lösenord',
		choosePassword:
			'Lösenordet väljer du själv, och ingen annan får se det. Låt gärna webbläsaren eller en lösenordshanterare föreslå och spara det.',
		newPassword: 'Nytt lösenord',
		passwordRule: 'Minst 12 tecken.',
		savePassword: 'Spara lösenordet',
		linkInvalidTitle: 'Länken gäller inte',
		linkInvalid:
			'Länken är redan använd, har ersatts av en nyare eller är för gammal. Be en administratör om en ny.',
		toSignIn: 'Till inloggningen',
		companies: 'Företag',
		chooseCompany: 'Välj företag',
		noCompanies: 'Du har ingen roll i något företag ännu. Be en administratör lägga till dig.',
		allCompanies: 'Alla företag',
		switchCompany: 'Byt företag',
		companyStates: {
			ready: 'Klart',
			loading: 'Läses in',
			resting: 'Vilar, läses in när det öppnas',
			unavailable: 'Går inte att öppna just nu'
		},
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
		orThrough: 'Eller logga in med kontot du har hos organisationen.',
		signInThrough: (service: string) => `Logga in med ${service}`,
		signInErrors: {
			unavailable:
				'Inloggningstjänsten gick inte att nå eller svarade inte som väntat. Försök igen om en stund.',
			denied: 'Inloggningen avbröts hos inloggningstjänsten.',
			expired: 'Inloggningen tog för lång tid eller påbörjades i en annan webbläsare. Försök igen.',
			invalid:
				'Inloggningstjänstens svar godtogs inte. Försök igen, och säg till en administratör om det händer igen.',
			'no-user':
				'Inloggningstjänsten känner dig, men du har ingen användare här. Be en administratör lägga till dig.',
			disabled: 'Din användare är avstängd. Kontakta en administratör.',
			busy: 'Många loggar in just nu. Försök igen strax.',
			'proxy-no-user':
				'Du är inloggad hos serverns inloggning, men har ingen användare här. Be en administratör lägga till dig.',
			'proxy-disabled': 'Din användare är avstängd. Kontakta en administratör.'
		},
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
		defaultSeries: 'Verifikationsserie',
		shortcuts: 'Genvägar'
	},
	accounts: {
		title: 'Kontoplan',
		add: 'Nytt konto',
		search: 'Sök konto',
		searchPlaceholder: 'Nummer eller namn',
		showHidden: 'Visa dolda konton',
		caption: (from: string, to: string) => `Konton med saldo för perioden ${from} till ${to}`,
		number: 'Nummer',
		name: 'Namn',
		type: 'Typ',
		currency: 'Valuta',
		balance: 'Saldo',
		actions: 'Åtgärder',
		parent: 'Ligger under',
		noParent: 'Inget (överst)',
		description: 'Beskrivning',
		placeholder: 'Rubrikkonto',
		placeholderHelp: 'Ett rubrikkonto samlar andra konton och kan inte bokföras på.',
		hidden: 'Dolt',
		hiddenHelp: 'Ett dolt konto visas inte när man väljer konto.',
		numberHelp: 'Till exempel 1930.',
		currencyHelp: 'Lämna tomt för företagets valuta. Kan inte ändras i efterhand.',
		vatBox: 'Momsruta',
		noVatBox: 'Ingen',
		vatBoxHelp: 'Den ruta i momsdeklarationen som kontots belopp räknas till.',
		reportingCode: 'Redovisningskod (SRU)',
		reportingCodeShort: 'SRU',
		reportingCodeHelp:
			'Koder för inkomstdeklarationen, till exempel 7410. Flera skiljs åt med mellanslag. Ett par som 7411/7510 har en kod för positivt saldo och en för negativt.',
		reviewVatBoxes: 'Momsrutor',
		reviewSruCodes: 'Redovisningskoder',
		updateChart: 'Uppdatera kontoplanen',
		leftChartBadge: (day: string) => `Inte i kontoplanen från ${day}`,
		replacedBy: (account: string) => `Ersatt av ${account}`,
		earlierName: (name: string, until: string) => `Hette ${name} före ${until}`,
		headingBadge: 'Rubrik',
		hiddenBadge: 'Dolt',
		edit: (account: string) => `Ändra ${account}`,
		remove: (account: string) => `Ta bort ${account}`,
		addTitle: 'Nytt konto',
		editTitle: (account: string) => `Ändra konto ${account}`,
		formDescription: 'Fält märkta med * måste fyllas i.',
		removeTitle: (account: string) => `Ta bort konto ${account}?`,
		removeBody: 'Kontot tas bort ur kontoplanen. Ett konto som används kan inte tas bort.',
		added: (account: string) => `Konto ${account} lades till.`,
		saved: (account: string) => `Konto ${account} sparades.`,
		removed: (account: string) => `Konto ${account} togs bort.`,
		empty: 'Kontoplanen är tom.',
		chart: {
			title: 'Välj kontoplan',
			intro:
				'Kontoplanen är tom. Läs in en färdig kontoplan här, eller lägg upp konton ett och ett med Nytt konto.',
			legend: 'Kontoplan att läsa in',
			load: 'Läs in kontoplanen',
			loading: 'Kontoplanen läses in …',
			loaded: (count: number) => `${count} konton lästes in.`,
			skipped: (numbers: string) =>
				`Kontonummer som fanns två gånger i mallen lästes in en gång: ${numbers}.`
		},
		noMatch: 'Inget konto matchar sökningen.',
		count: (shown: number, total: number) => `${shown} av ${total} konton`,
		nameMissing: 'Kontot behöver ett namn.',
		types: {
			asset: 'Tillgång',
			bank: 'Bank',
			cash: 'Kassa',
			receivable: 'Kundfordringar',
			payable: 'Leverantörsskulder',
			liability: 'Skuld',
			equity: 'Eget kapital',
			income: 'Intäkt',
			expense: 'Kostnad',
			other: 'Annat'
		}
	},
	vouchers: {
		title: 'Verifikationer',
		newTitle: 'Ny verifikation',
		editTitle: 'Ändra verifikation',
		viewTitle: (voucher: string) => `Verifikation ${voucher}`,
		formDescription: 'Fält märkta med * måste fyllas i. Ctrl+Enter sparar.',
		date: 'Datum',
		dateHelp: 'Kortformer: 15, 15/1, + och −.',
		series: 'Serie',
		text: 'Text',
		linesCaption: 'Verifikationens rader',
		row: 'Rad',
		account: 'Konto',
		accountName: 'Benämning',
		lineText: 'Radtext',
		foreign: 'I kontots valuta',
		sum: 'Summa',
		difference: 'Differens',
		balanced: 'Debet och kredit är lika.',
		debitLarger: (amount: string) => `Differens ${amount}: debet är större.`,
		creditLarger: (amount: string) => `Differens ${amount}: kredit är större.`,
		addLine: 'Ny rad',
		removeLine: (row: number) => `Ta bort rad ${row}`,
		save: 'Spara verifikationen',
		saved: 'Verifikationen sparades.',
		changed: 'Ändringen sparades.',
		removed: 'Verifikationen togs bort.',
		remove: 'Ta bort verifikationen',
		removeTitle: 'Ta bort verifikationen?',
		removeBody: 'En preliminär verifikation kan tas bort. Det går inte att ångra.',
		locked: (date: string) =>
			`Datumet ligger i en period som redan är bokförd (till och med ${date}).`,
		problemsTitle: 'Verifikationen kan inte sparas än',
		problemOnRow: (row: number, problem: string) => `Rad ${row}: ${problem}`,
		problems: {
			'line.account-missing': 'Raden saknar konto.',
			'line.account-unknown': 'Kontot går inte att bokföra på.',
			'line.amount-missing': 'Raden saknar belopp.',
			'line.amount-invalid': 'Beloppet ska vara ett tal större än noll.',
			'line.both-sides': 'Raden har belopp i både debet och kredit.',
			'line.foreign-missing': 'Beloppet i kontots valuta saknas.',
			'line.foreign-invalid': 'Beloppet i kontots valuta ska vara ett tal större än noll.'
		},
		noAccount: 'Inget konto matchar.',
		draftRestored: 'Det du hade påbörjat finns kvar.',
		clear: 'Töm',
		posted: 'Bokförd',
		draft: 'Preliminär',
		postedNote: 'En bokförd verifikation kan inte ändras, bara rättas.',
		of: {
			invoice: 'Faktura',
			'supplier-invoice': 'Leverantörsfaktura',
			payment: 'Betalning',
			'cash-closing': 'Årets obetalda fakturor'
		},
		ofNote: {
			invoice:
				'Verifikationen hör till en faktura och ändras inte för sig. En utställd faktura rättas med en kreditfaktura.',
			'supplier-invoice':
				'Verifikationen hör till en leverantörsfaktura och ändras inte för sig. Ändra eller ta bort fakturan i stället.',
			payment:
				'Verifikationen hör till en betalning och ändras inte för sig. Ta tillbaka betalningen i stället.',
			'cash-closing':
				'Verifikationen har de fakturor som var obetalda vid årets slut och ändras inte för sig. Ta tillbaka den under Räkenskapsår i stället.'
		},
		voided: (program?: string) => (program ? `Makulerad i ${program}` : 'Makulerad'),
		voidedNote:
			'Verifikationen var makulerad när bokföringen flyttades hit. Den har kvar sitt nummer, så att numreringen är obruten, men inga belopp.',
		entered: 'Registrerad',
		corrects: 'Rättar',
		correctedBy: 'Rättad av',
		replaces: 'Ersätter',
		backToList: 'Till verifikationslistan',
		list: {
			caption: 'Verifikationer, senaste först',
			search: 'Sök',
			searchPlaceholder: 'Text, belopp eller A 12',
			searchHelp: 'Text, ett belopp, eller ett verifikationsnummer som A 12 eller #12.',
			searchedText: (text: string) => `Söker texten ”${text}”.`,
			searchedAmount: (amount: string) => `Söker beloppet ${amount}.`,
			searchedVoucher: (voucher: string) => `Söker verifikation nummer ${voucher}.`,
			from: 'Från och med',
			to: 'Till och med',
			status: 'Status',
			all: 'Alla',
			onlyDrafts: 'Preliminära',
			onlyPosted: 'Bokförda',
			allSeries: 'Alla serier',
			account: 'Konto',
			number: 'Ver.nr',
			amount: 'Belopp',
			empty: 'Inga verifikationer.',
			noMatch: 'Inga verifikationer matchar urvalet.',
			more: 'Visa fler',
			shown: (count: number) => `${count} verifikationer visas`,
			open: (voucher: string) => `Öppna ${voucher}`
		}
	},
	documents: {
		title: 'Underlag',
		none: 'Inga underlag.',
		choose: 'Välj filer',
		photograph: 'Fotografera',
		dropHelp: 'Eller släpp filer på sidan, eller klistra in en bild.',
		dropNow: 'Släpp filerna för att lägga till dem.',
		atMost: (size: string) => `Högst ${size} per fil.`,
		pastedName: (moment: string, ending: string) => `Urklipp ${moment}.${ending}`,
		emptyFile: 'Filen är tom.',
		tooLarge: (size: string) => `Filen är för stor. Högst ${size} per fil.`,
		sending: 'Filer som laddas upp',
		sendingCount: (count: number) =>
			count === 1 ? 'Laddar upp 1 fil.' : `Laddar upp ${count} filer.`,
		progressOf: (name: string) => `Uppladdning av ${name}`,
		retry: 'Försök igen',
		giveUp: (name: string) => `Avbryt ${name}`,
		added: (name: string) => `${name} lades till.`,
		showing: (name: string) => `Underlaget ${name}`,
		openAlone: 'Öppna i ny flik',
		save: 'Ladda ned',
		broken: 'Filen går inte att visa.',
		pdfElsewhere: 'Webbläsaren visar inte PDF-filer i sidan. Öppna filen i en ny flik.',
		notShown: 'Filer av den här typen visas inte i webbläsaren. Ladda ned filen för att öppna den.',
		sameFile: 'Samma fil finns redan:',
		sameInInbox: (name: string) => `${name}, inte bokförd.`,
		unlink: 'Koppla loss',
		unlinkOne: (name: string) => `Koppla loss ${name}`,
		unlinked: (name: string) => `${name} hör inte längre till verifikationen.`,
		removeOne: (name: string) => `Radera ${name}`,
		removed: (name: string) => `${name} raderades.`,
		notLinked: (name: string) => `${name} kunde inte kopplas till verifikationen.`,
		strike: 'Markera som felaktigt',
		strikeOne: (name: string) => `Markera ${name} som felaktigt`,
		strikeTitle: 'Markera underlaget som felaktigt',
		strikeBody: (name: string) =>
			`${name} ligger på en bokförd verifikation och tas därför inte bort. Det visas överstruket, med vem som gjorde det, när och varför.`,
		struck: 'Felaktigt.',
		struckBy: (moment: string, who: string) => (who ? `${who}, ${moment}:` : `${moment}:`),
		struckDone: 'Underlaget är markerat som felaktigt.',
		intro:
			'Underlag som inte är bokförda än. Välj ett och registrera verifikationen bredvid, eller koppla det till en som finns.',
		view: 'Visa',
		viewInbox: 'Inkorgen',
		viewAll: 'Alla underlag',
		search: 'Sök namn eller anteckning',
		inboxEmpty: 'Inkorgen är tom.',
		noMatch: 'Inga underlag matchar urvalet.',
		include: (name: string) => `Ta med ${name} på samma verifikation`,
		includeShort: 'Ta med',
		together: (count: number) =>
			count === 1 ? 'Ett underlag till följer med.' : `${count} underlag till följer med.`,
		register: 'Ny verifikation',
		existing: 'Befintlig verifikation',
		find: 'Sök verifikation',
		foundVouchers: 'Verifikationer som matchar, senaste först.',
		withoutDocuments: 'Senaste verifikationerna utan underlag.',
		link: 'Koppla',
		linkTo: (voucher: string) => `Koppla till ${voucher}`,
		linked: (name: string, voucher: string) => `${name} hör nu till ${voucher}.`,
		unposted: 'den preliminära verifikationen',
		addedAt: 'Uppladdat',
		addedBy: (moment: string, who: string) => (who ? `${moment} av ${who}` : moment),
		on: 'Hör till',
		onNone: 'Ingen verifikation',
		name: 'Namn',
		note: 'Anteckning',
		edit: 'Ändra namn och anteckning',
		editTitle: 'Namn och anteckning',
		editBody: 'Filen ändras aldrig, bara vad den kallas här.',
		changed: 'Uppgifterna sparades.',
		choosePrompt: 'Välj ett underlag för att se det och bokföra det.',
		waiting: 'Underlag i inkorgen',
		count: (count: number) => (count === 1 ? '1 underlag' : `${count} underlag`),
		filter: 'Underlag',
		filterAll: 'Alla',
		filterWith: 'Har underlag',
		filterWithout: 'Saknar underlag'
	},
	templates: {
		title: 'Konteringsmallar',
		intro:
			'En konteringsmall är en verifikation att utgå från: konton, och hur ett belopp fördelas på dem. Välj en mall i registreringen, eller skriv /namn och ett belopp på snabbraden.',
		add: 'Ny mall',
		caption: 'Konteringsmallar, efter namn',
		name: 'Namn',
		text: 'Verifikationstext',
		series: 'Serie',
		defaultSeries: 'Standardserien',
		lines: 'Rader',
		edit: (name: string) => `Ändra mallen ${name}`,
		remove: (name: string) => `Ta bort mallen ${name}`,
		addTitle: 'Ny konteringsmall',
		editTitle: (name: string) => `Ändra mallen ${name}`,
		formDescription:
			'Fält märkta med * måste fyllas i. Precis en rad tar resten, så att verifikationen alltid går jämnt upp.',
		nameHelp: 'Högst 60 tecken. Det är namnet som skrivs efter / på snabbraden.',
		linesCaption: 'Mallens rader',
		row: 'Rad',
		account: 'Konto',
		accountName: 'Benämning',
		share: 'Fördelning',
		shares: {
			amount: 'Fast belopp',
			percent: 'Procent',
			rest: 'Resten'
		},
		side: 'Sida',
		value: 'Värde',
		lineText: 'Radtext',
		addLine: 'Ny rad',
		removeLine: (row: number) => `Ta bort rad ${row}`,
		problemsTitle: 'Mallen kan inte sparas än',
		problems: {
			'name-missing': 'Mallen behöver ett namn.',
			'name-too-long': 'Namnet får vara högst 60 tecken.',
			'too-few-lines': 'En mall behöver minst två rader.',
			'too-many-lines': 'En mall får ha högst 40 rader.',
			'rest-line': 'Precis en rad ska ta resten.',
			'account-missing': 'Raden saknar konto.',
			'value-invalid': 'Värdet ska vara ett tal större än noll (procent högst 1000).'
		},
		added: (name: string) => `Mallen ${name} lades till.`,
		saved: (name: string) => `Mallen ${name} sparades.`,
		removed: (name: string) => `Mallen ${name} togs bort.`,
		removeTitle: (name: string) => `Ta bort mallen ${name}?`,
		removeBody: 'Mallen tas bort. Verifikationer som har gjorts med den påverkas inte.',
		empty: 'Det finns inga konteringsmallar än.',
		accountGone: 'Kontot finns inte längre',
		use: 'Använd en konteringsmall',
		template: 'Mall',
		choose: 'Välj mall',
		amount: 'Belopp att fördela',
		amountHelp: 'Lämna tomt för att bara få kontona.',
		apply: 'Använd mallen',
		amountInvalid: 'Beloppet ska vara ett tal större än noll.',
		chooseFirst: 'Välj en mall först.',
		applied: (name: string) => `Mallen ${name} ligger i tabellen.`,
		saveAs: 'Spara som mall'
	},
	reports: {
		controls: 'Rapportens urval',
		period: 'Period',
		from: 'Från och med',
		to: 'Till och med',
		fiscalYear: (from: string, to: string) => `Räkenskapsåret ${from} – ${to}`,
		thisMonth: 'Den här månaden',
		lastMonth: 'Förra månaden',
		customPeriod: 'Eget intervall',
		periodInvalid: 'Perioden ska vara två datum, det första inte efter det andra.',
		includeDrafts: 'Ta med preliminära',
		more: 'Visa fler',
		all: 'Läs in alla rader',
		noEntries: 'Inga bokförda rörelser i perioden.',
		noEntriesWithDrafts: 'Inga rörelser i perioden.',
		voucher: 'Ver.nr',
		unposted: 'Preliminär',
		counterAccounts: 'Motkonto',
		inCurrency: (currency: string) => `I ${currency}`,
		opening: 'Ingående saldo',
		closing: 'Utgående saldo',
		periodSums: 'Periodens omslutning',
		openVoucher: (voucher: string, date: string) => `Öppna verifikationen ${voucher} den ${date}`,
		ledgerCaption: (account: string) => `Huvudbok för konto ${account}`,
		ledger: {
			title: 'Huvudbok',
			account: 'Konto',
			allAccounts: 'Alla konton',
			oneAccount: 'Ett konto',
			mode: 'Visa',
			chooseAccount: 'Välj ett konto för att se dess rörelser, eller visa alla konton i följd.',
			previous: 'Föregående konto',
			next: 'Nästa konto',
			shown: (accounts: number, lines: number) => `${accounts} konton och ${lines} rader visas`,
			linesShown: (lines: number) => `${lines} rader visas`
		},
		trialBalance: {
			title: 'Saldobalans',
			caption: (from: string, to: string) => `Saldobalans för perioden ${from} till ${to}`,
			openingColumn: 'Ingående saldo',
			closingColumn: 'Utgående saldo',
			sum: 'Summa',
			openLedger: (account: string) => `Huvudbok för ${account}`,
			count: (accounts: number) => `${accounts} konton`
		},
		statements: {
			balanceTitle: 'Balansrapport',
			resultTitle: 'Resultatrapport',
			caption: (title: string, from: string, to: string) =>
				`${title} för perioden ${from} till ${to}`,
			item: 'Rubrik och konto',
			compare: 'Jämför med föregående år',
			showAccounts: 'Visa konton',
			unbalancedTitle: 'Rapporten går inte jämnt upp',
			unbalanced: (amount: string) =>
				`Tillgångarna skiljer sig från eget kapital och skulder med ${amount}. Kontrollera bokföringen.`,
			columns: {
				opening: 'Ingående balans',
				period: 'Period',
				closing: 'Utgående balans',
				'previous-closing': 'Utgående balans året före',
				year: 'Ackumulerat',
				'previous-period': 'Period året före',
				'previous-year': 'Ackumulerat året före'
			}
		},
		journal: {
			title: 'Grundbok',
			intro: 'Verifikationerna i den ordning de registrerades.',
			caption: 'Verifikationer i registreringsordning',
			order: 'Nr',
			entered: 'Registrerad',
			shown: (count: number) => `${count} verifikationer visas`
		}
	},
	vat: {
		title: 'Moms',
		intro:
			'Momsen räknas fram ur kontonas momsrutor, period för period. När en period redovisas förs momsen om till ett avräkningskonto, perioden bokförs och beloppen sparas tillsammans med filen till Skatteverket.',
		notChosenTitle: 'Momsperioden är inte vald',
		notChosen:
			'Välj i inställningarna hur ofta företaget redovisar moms och från vilken dag den redovisas här.',
		notChosenAsk: 'En administratör väljer i inställningarna hur ofta företaget redovisar moms.',
		noVatTitle: 'Företaget redovisar inte moms',
		noVat: 'Det är valt i inställningarna.',
		toSettings: 'Till inställningarna',
		suggestionsWaiting: (count: number) =>
			count === 1
				? '1 konto har en annan momsruta än den som föreslås, eller ingen.'
				: `${count} konton har en annan momsruta än den som föreslås, eller ingen.`,
		seeSuggestions: 'Granska förslagen',
		caption: 'Momsperioder, senaste först',
		period: 'Period',
		due: 'Ska vara inne',
		dueWithTaxReturn: 'Följer inkomstdeklarationen',
		dueHelp:
			'Infaller dagen på en helgdag eller lördag gäller nästa vardag; det är inte inräknat. För helårsmoms beror dagen på företagsformen.',
		state: 'Läge',
		states: {
			open: 'Inte redovisad',
			reported: 'Redovisad',
			changed: 'Ändrad efter redovisningen'
		},
		running: 'Pågår',
		toPay: 'Att betala',
		toPayHelp: 'Beloppen räknar med preliminära verifikationer. Minus är moms att få tillbaka.',
		empty: 'Inga momsperioder än.',
		backToList: 'Till momsperioderna',
		reportTitle: (period: string) => `Moms ${period}`,
		reportCaption: (period: string) => `Momsrapport för ${period}`,
		days: 'Perioden',
		box: 'Ruta',
		item: 'Rad i deklarationen',
		amount: 'Enligt bokföringen',
		declared: 'Deklareras',
		declaredHelp: 'hela kronor',
		allBoxes: 'Visa tomma rutor',
		sections: {
			sales: 'Momspliktig försäljning eller uttag exklusive moms',
			output: 'Utgående moms på försäljning eller uttag',
			purchases: 'Momspliktiga inköp vid omvänd skattskyldighet',
			'purchases-output': 'Utgående moms på inköpen',
			exempt: 'Försäljning med mera som är undantagen från moms',
			import: 'Beskattningsunderlag vid import',
			'import-output': 'Utgående moms på import',
			input: 'Ingående moms',
			total: 'Moms att betala eller få tillbaka'
		},
		remarksTitle: 'Att se över',
		stopsTitle: 'Hindrar redovisningen',
		remarkCount: (count: number) => `Antal: ${count}.`,
		transfersTitle: 'Omföringar som inte räknas med',
		transfersHelp: 'De flyttar momsen till avräkningskontot och ändrar inte vad som deklareras.',
		movedTitle: 'Verifikationer med annat datum',
		movedHelp: 'De hör till den här perioden och räknas med.',
		report: {
			title: 'Redovisa perioden',
			again: 'Redovisa perioden igen',
			intro:
				'Momsen förs om till avräkningskontot, allt till och med periodens sista dag bokförs och beloppen sparas. Ingenting skickas till Skatteverket.',
			changed:
				'Bokföringen säger något annat än det som är redovisat. En rättelsedeklaration ersätter den förra i sin helhet.',
			notYet: (end: string) => `Perioden kan redovisas när den är slut, efter ${end}.`,
			unchanged: 'Perioden är redovisad och bokföringen har inte ändrats sedan dess.',
			hindered: 'Det här måste ordnas först:',
			open: 'Redovisa …',
			confirmTitle: (period: string) => `Redovisa momsen för ${period}?`,
			confirmBody: 'Det går inte att ångra. Fel som hittas senare rättas med en ny deklaration.',
			toPay: (amount: string) => `Att betala: ${amount} kr`,
			toReceive: (amount: string) => `Att få tillbaka: ${amount} kr`,
			nothing: 'Ingen moms att betala eller få tillbaka.',
			posts: (count: number, end: string) =>
				count === 0
					? `Bokföringen låses till och med ${end}.`
					: `${count === 1 ? '1 preliminär verifikation' : `${count} preliminära verifikationer`} bokförs, och bokföringen låses till och med ${end}.`,
			transfer: (date: string) => `Omföringen av momsen, daterad ${date}`,
			noTransfer: 'Det finns ingen moms att föra om.',
			notFiled:
				'Ingenting skickas till Skatteverket. Deklarationen är lämnad först när filen är uppladdad i e-tjänsten Momsdeklaration och underskriven där.',
			confirm: 'Redovisa',
			done: (period: string) => `Momsen för ${period} är redovisad i bokföringen`,
			nextStep:
				'Deklarationen är inte lämnad än. Hämta filen, ladda upp den i Skatteverkets e-tjänst Momsdeklaration och skriv under där.',
			planChanged: 'Något har registrerats eller ändrats sedan rapporten visades. Här är den nya.'
		},
		returnsTitle: 'Redovisat',
		returnsCaption: 'Momsdeklarationer för perioden',
		returnsHelp:
			'Programmet vet att en fil har tagits fram, inte att den är inlämnad. Deklarationen är lämnad när filen är uppladdad och underskriven hos Skatteverket.',
		returnNumber: 'Nr',
		madeAt: 'Redovisad',
		madeBy: 'Av',
		voucher: 'Omföring',
		openTransfer: (number: number) => `Omföring för deklaration ${number}`,
		file: 'Fil',
		getFile: 'Hämta filen',
		getFileOf: (number: number) => `Hämta filen till deklaration ${number}`,
		replaced: 'ersatt',
		draftFile: 'Hämta ett utkast till filen',
		howToUpload: 'Så laddar du upp filen (skatteverket.se)',
		next: 'Moms',
		nextOpen: (period: string, due: string) => (due ? `${period}, ska vara inne ${due}` : period),
		belongsTo: 'Hör till momsperiod',
		belongsToDate: 'Den som datumet ligger i',
		belongsToHelp:
			'För det som hör till en period som redan är redovisad. Perioden visas sedan som ändrad och redovisas igen.',
		movesVatOf: 'För om momsen för',
		suggestions: {
			title: 'Momsrutor för kontona',
			intro: (source: string) =>
				`Förslagen följer kontonumren i ${source}. Inget ändras förrän du har godkänt det. Se efter att kontona används så som deras namn säger.`,
			caption: 'Konton där förslaget skiljer sig från vad kontot har',
			choose: 'Välj',
			chooseOne: (account: string) => `Välj ${account}`,
			chooseAll: 'Välj alla',
			current: 'Har nu',
			none: 'ingen',
			suggested: 'Förslag',
			accept: (count: number) => (count === 1 ? 'Godkänn 1 förslag' : `Godkänn ${count} förslag`),
			accepted: (count: number) =>
				count === 1 ? '1 konto fick sin momsruta.' : `${count} konton fick sina momsrutor.`,
			changed: 'Kontoplanen har ändrats under tiden. Här är förslagen som de är nu.',
			nothing: 'Kontona har redan de momsrutor som föreslås.',
			leftOutTitle: 'Konton utan förslag',
			leftOutHelp: 'De har med moms eller försäljning att göra men får ingen ruta av sig själva.',
			backToAccounts: 'Till kontoplanen'
		}
	},
	sru: {
		title: 'Deklaration',
		intro:
			'Räkenskapsschemat i inkomstdeklarationen räknas fram ur kontonas redovisningskoder, räkenskapsår för räkenskapsår. Filerna som görs här innehåller räkenskapsschemat och laddas upp hos Skatteverket. Resten av deklarationen görs inte här, och den skrivs under hos Skatteverket.',
		noFormTitle: 'Företagsformen är inte vald',
		noForm: 'Välj i inställningarna om företaget är ett aktiebolag eller en enskild firma.',
		noFormAsk:
			'En administratör väljer i inställningarna om företaget är ett aktiebolag eller en enskild firma.',
		suggestedForm: (form: string) =>
			`Organisationsnumret och kontoplanen tyder på: ${form.toLowerCase()}.`,
		toSettings: 'Till inställningarna',
		suggestionsWaiting: (count: number) =>
			count === 1
				? '1 konto har en annan redovisningskod än den som föreslås, eller ingen.'
				: `${count} konton har en annan redovisningskod än den som föreslås, eller ingen.`,
		seeSuggestions: 'Granska förslagen',
		caption: 'Räkenskapsår, senaste först',
		year: 'Räkenskapsår',
		form: 'Blankett',
		forms: {
			INK2R: 'INK2R, räkenskapsschemat för aktiebolag',
			NE: 'NE, balans- och resultatdelen för enskild firma'
		},
		period: 'Beskattningsperiod',
		state: 'Läge',
		states: {
			open: 'Inga filer gjorda',
			filed: 'Filer gjorda',
			changed: 'Ändrad efter filerna',
			none: 'Ingen blankett'
		},
		running: 'Pågår',
		filedAt: 'Filer gjorda',
		listHelp:
			'Programmet vet att filer har gjorts, inte att de är inlämnade. Deklarationen är lämnad när den är underskriven hos Skatteverket.',
		empty: 'Inga räkenskapsår är upplagda än.',
		backToList: 'Till deklarationen',
		statementTitle: (days: string) => `Räkenskapsschema ${days}`,
		result: 'Årets resultat',
		rowsCaption: (days: string) => `Blankettens fält för ${days}`,
		allFields: 'Visa tomma fält',
		noRows: 'Inget konto med redovisningskod har något belopp det här året.',
		field: 'Fält',
		row: 'Rad',
		item: 'Rad i blanketten',
		amount: 'Enligt bokföringen',
		filed: 'Deklareras',
		filedHelp: 'hela kronor',
		parts: {
			assets: 'Tillgångar',
			'equity-liabilities': 'Eget kapital och skulder',
			result: 'Resultat',
			year: 'Årets resultat'
		},
		resultAdded: (amount: string) =>
			`Här ingår årets resultat, som inte är omfört till ett konto: ${amount}`,
		rowsHelp: (block: string) =>
			`Fälten är Skatteverkets för ${block}. Beloppen lämnas i hela kronor, och ören stryks. Ett fält som blanketten skriver med minus lämnas som ett positivt belopp.`,
		notesTitle: 'Att se över',
		stopsTitle: 'Hindrar filerna',
		findingFields: (fields: string) => `Fält: ${fields}.`,
		findingAccounts: (accounts: string) => `Konton: ${accounts}.`,
		make: {
			title: 'Gör filerna',
			again: 'Gör filerna igen',
			intro:
				'Filerna INFO.SRU och BLANKETTER.SRU görs av det som visas här, och det de säger sparas med historik. Ingenting skickas till Skatteverket.',
			changed:
				'Bokföringen säger något annat än de senaste filerna. Nya filer ersätter de förra i sin helhet.',
			unchanged: 'Filerna är gjorda och bokföringen har inte ändrats sedan dess.',
			open: 'Gör filerna …',
			notAllowed: 'En administratör eller redovisare gör filerna.',
			confirmTitle: (days: string) => `Göra filerna för ${days}?`,
			confirmBody:
				'Det som filerna säger sparas och går inte att ta bort. Ändras bokföringen senare görs nya filer.',
			block: 'Blankettblock',
			withNotes: (count: number) =>
				count === 1
					? 'Det finns 1 sak att se över. Den hindrar inte filerna.'
					: `Det finns ${count} saker att se över. De hindrar inte filerna.`,
			notSent:
				'Ingenting skickas till Skatteverket. Deklarationen är lämnad först när den är underskriven där.',
			confirm: 'Gör filerna',
			done: (number: number) => `Filerna är gjorda (nr ${number})`,
			nextStep: {
				INK2R:
					'Deklarationen är inte lämnad än. Filerna innehåller bara räkenskapsschemat (INK2R). Huvudblanketten (INK2) och de skattemässiga justeringarna (INK2S), som ett aktiebolag också lämnar, görs inte här. Det är inte prövat att Skatteverket tar emot räkenskapsschemat för sig: kontrollera hos Skatteverket hur resten lämnas innan filerna laddas upp i e-tjänsten för filöverföring. Deklarationen skrivs under hos Skatteverket.',
				NE: 'Deklarationen är inte lämnad än. Filerna innehåller balans- och resultatdelen av NE-bilagan. Hämta båda filerna och läs in dem i Skatteverkets e-tjänst för inkomstdeklarationen, där resten fylls i och deklarationen skrivs under.'
			},
			changedMeanwhile:
				'Något har registrerats eller ändrats sedan raderna visades. Här är de som de är nu.'
		},
		filingsTitle: 'Gjorda filer',
		filingsCaption: 'Filer som har gjorts för räkenskapsåret',
		filingsHelp:
			'De senaste filerna gäller. Äldre filer finns kvar för att visa vad som togs fram då.',
		filingNumber: 'Nr',
		madeAt: 'Gjorda',
		madeBy: 'Av',
		files: 'Filer',
		replaced: 'ersatt',
		getFileOf: (name: string, number: number) => `Hämta ${name} från filerna nr ${number}`,
		suggestions: {
			title: 'Redovisningskoder för kontona',
			intro: (form: string) =>
				`Koderna är fält i ${form}, och förslagen följer kontonumren. Inget ändras förrän du har godkänt det. Se efter att kontona används så som deras namn säger.`,
			caption: 'Konton där förslaget skiljer sig från vad kontot har',
			none: 'ingen',
			review: 'Att granska',
			reviewHelp: (count: number) =>
				count === 1
					? '1 konto är märkt Att granska: kontonumret avgör inte ensamt var det hör hemma. Det är inte förvalt.'
					: `${count} konton är märkta Att granska: kontonumret avgör inte ensamt var de hör hemma. De är inte förvalda.`,
			accepted: (count: number) =>
				count === 1
					? '1 konto fick sin redovisningskod.'
					: `${count} konton fick sina redovisningskoder.`,
			changed: 'Kontoplanen har ändrats under tiden. Här är förslagen som de är nu.',
			nothing: 'Kontona har redan de redovisningskoder som föreslås.'
		}
	},
	chartEdition: {
		title: 'Uppdatera kontoplanen',
		intro:
			'Företagets konton jämförs med en nyare kontoplan, konto för konto på numret. Först visas vad som skulle ändras. Ingenting ändras förrän du har sett det och valt.',
		noRight: 'Kontoplanen uppdateras av en administratör eller en redovisare.',
		backToAccounts: 'Till kontoplanen',
		template: 'Kontoplan att byta till',
		current: (title: string) => `Företaget har nu: ${title}.`,
		day: 'Gäller från',
		dayNext: (day: string) => `Första dagen i nästa räkenskapsår, ${day}`,
		dayCurrent: (day: string) => `Första dagen i det här räkenskapsåret, ${day}`,
		dayHelp:
			'Bytet gäller från första dagen i ett räkenskapsår. Äldre år behåller sina kontonamn och sin rapportuppställning.',
		show: 'Visa vad som ändras',
		reading: 'Kontoplanerna jämförs …',
		planTitle: (title: string, day: string) => `${title} från ${day}`,
		nothing: 'Företaget har redan den här kontoplanen. Det finns ingenting att ändra.',
		fromUnknown:
			'Programmet känner inte den kontoplan som företaget har nu. Därför kan inget konto sägas ha tagits bort: de som inte finns i den nya kontoplanen räknas som företagets egna.',
		layout:
			'Balansrapporten och resultatrapporten får den nya kontoplanens uppställning från den dagen.',
		showAccounts: (count: number) => (count === 1 ? 'Visa kontot' : `Visa de ${count} kontona`),
		account: 'Konto',
		added: {
			title: 'Nya konton',
			count: (count: number) =>
				count === 1 ? '1 konto läggs till.' : `${count} konton läggs till.`,
			caption: 'Konton som läggs till'
		},
		names: {
			title: 'Ändrade namn',
			intro:
				'Ett valt konto får kontoplanens namn från dagen för bytet. Äldre år visar namnet som gällde då. Ta bort markeringen för de konton som ska behålla sitt namn.',
			caption: 'Konton som har ett annat namn i kontoplanen',
			choose: 'Välj',
			chooseAll: 'Ta alla nya namn',
			chooseOne: (account: string) => `Ta det nya namnet för ${account}`,
			oldName: 'Namn nu',
			newName: 'Namn i kontoplanen',
			chosen: (chosen: number, total: number) => `${chosen} av ${total} namn byts.`,
			numbered: (count: number) =>
				count === 1
					? 'Ta bort numret som står först i namnet på 1 konto'
					: `Ta bort numret som står först i namnet på ${count} konton`,
			numberedHelp:
				'I äldre kontoplaner börjar varje namn med kontots nummer. Namnet i övrigt är detsamma.'
		},
		places: {
			title: 'Annan rubrik',
			count: (count: number) =>
				count === 1
					? '1 konto flyttas till den rubrik det har i den nya kontoplanen.'
					: `${count} konton flyttas till den rubrik de har i den nya kontoplanen.`
		},
		types: {
			title: 'Annan kontotyp',
			changed: (count: number) =>
				count === 1
					? '1 konto utan verifikationer byter kontotyp.'
					: `${count} konton utan verifikationer byter kontotyp.`,
			kept: 'Konton med verifikationer behåller sin kontotyp, även om de har en annan i den nya kontoplanen.',
			caption: 'Konton som har en annan kontotyp i kontoplanen',
			oldType: 'Typ nu',
			newType: 'Typ i kontoplanen',
			changes: 'Byts',
			stays: 'Behålls'
		},
		gone: {
			title: 'Konton som inte finns kvar',
			usedIntro:
				'Konton med verifikationer behålls och märks som utgångna från dagen för bytet. Ett sådant konto kan få en ersättare. Den visas då på kontot, och står det något på ett balanskonto flyttas saldot till ersättaren med en verifikation på dagen för bytet.',
			caption: 'Konton med verifikationer som inte finns i den nya kontoplanen',
			balance: 'Saldo dagen före',
			replacement: 'Ersätts av',
			replacementFor: (account: string) => `Ersättare för ${account}`,
			replacementPlaceholder: 'Kontonummer',
			suggested: (account: string) => `Förslag: ${account}`,
			use: 'Använd förslaget',
			useFor: (account: string) => `Använd förslaget för ${account}`,
			look: 'Bör granskas',
			because: {
				'same-name': 'Kontot med samma namn.',
				moved: 'Kontot har flyttat till ett annat nummer.',
				narrower: 'Den nya kontoplanen delar upp kontot. Det här är det närmaste.'
			},
			hindrances: {
				unknown: 'Det finns inget sådant konto efter bytet, eller så är det en rubrik.',
				itself: 'Kontot kan inte ersätta sig självt.',
				posted:
					'Dagen för bytet är redan bokförd, så saldot kan inte flyttas. Lämna fältet tomt och flytta saldot för hand en senare dag.'
			},
			notMovable:
				'Dagen för bytet är redan bokförd. Ett konto som det står något på kan därför inte få en ersättare här: saldot flyttas i så fall för hand en senare dag.',
			unused: (count: number) =>
				count === 1
					? '1 konto utan verifikationer döljs.'
					: `${count} konton utan verifikationer döljs.`,
			unusedCaption: 'Konton utan verifikationer som döljs'
		},
		back: {
			title: 'Konton som finns i kontoplanen igen',
			intro:
				'De märktes som utgångna vid ett tidigare byte. Märkningen tas bort. Ett konto som är dolt förblir dolt.'
		},
		own: {
			title: 'Företagets egna konton',
			intro: (count: number) =>
				count === 1
					? '1 konto finns i ingen av kontoplanerna. Det lämnas som det är.'
					: `${count} konton finns i ingen av kontoplanerna. De lämnas som de är.`,
			hide: (count: number) =>
				count === 1
					? 'Dölj det egna konto som saknar verifikationer'
					: `Dölj de ${count} egna konton som saknar verifikationer`,
			caption: 'Företagets egna konton'
		},
		look: {
			title: 'Att se över efteråt',
			intro:
				'Det här pekar på konton som inte finns kvar i kontoplanen. Ingenting ändras i dem av bytet.',
			caption: 'Det som pekar på konton som inte finns kvar',
			what: 'Vad',
			kinds: {
				'voucher-template': 'Konteringsmall',
				setting: 'Inställning för moms',
				'invoice-setting': 'Inställning för fakturor',
				article: 'Artikel',
				customer: 'Kund',
				supplier: 'Leverantör',
				'bank-account': 'Bankkonto'
			}
		},
		change: 'Uppdatera kontoplanen',
		changing: 'Kontoplanen uppdateras …',
		fixFirst: 'Rätta ersättarna som är markerade ovan först.',
		confirmTitle: 'Uppdatera kontoplanen?',
		confirmBody: (title: string, day: string) =>
			`Företaget får kontoplanen ${title} från ${day}. Ett byte kan inte ångras, men det kan följas av ett nytt byte från ett senare år.`,
		changed: 'Något har ändrats under tiden. Här är ändringarna som de skulle bli nu.',
		done: {
			title: 'Kontoplanen är uppdaterad',
			summary: (title: string, day: string) => `Företaget har kontoplanen ${title} från ${day}.`,
			added: (count: number) => `Nya konton: ${count}`,
			renamed: (count: number) => `Nya namn: ${count}`,
			moved: (count: number) => `Flyttade till en annan rubrik: ${count}`,
			retyped: (count: number) => `Ny kontotyp: ${count}`,
			hidden: (count: number) => `Dolda: ${count}`,
			left: (count: number) => `Märkta som utgångna: ${count}`,
			back: (count: number) => `Finns i kontoplanen igen: ${count}`,
			voucher: 'Saldona flyttades med en verifikation, som är preliminär tills perioden bokförs.',
			toVoucher: 'Visa verifikationen',
			toAccounts: 'Visa kontoplanen',
			next: 'Granska gärna förslagen till momsrutor och redovisningskoder: konton som företaget redan hade behåller sina.'
		}
	},
	bank: {
		title: 'Bank',
		intro:
			'Läs in kontoutdrag från banken, pricka av raderna mot bokföringen och bokför det som saknas. Ingenting bokförs förrän någon har godkänt det.',
		noAccounts: 'Inget bankkonto är upplagt än.',
		noAccountsHelp:
			'Lägg upp ett bankkonto och säg vilket konto i bokföringen det är. Sedan kan kontoutdrag läsas in.',
		addAccount: 'Nytt bankkonto',
		editAccount: 'Ändra bankkontot',
		account: 'Bankkonto',
		readIn: 'Läs in kontoutdrag',
		reconcile: 'Avstämning',
		toDo: (count: number) => (count === 1 ? '1 rad att göra' : `${count} rader att göra`),
		through: (date: string, balance: string) =>
			balance ? `inläst till och med ${date}, saldo ${balance}` : `inläst till och med ${date}`,
		nothingRead: 'Inget kontoutdrag är inläst för kontot.',
		show: 'Visa',
		states: { todo: 'Att göra', done: 'Klar', struck: 'Struken' },
		allStates: 'Alla',
		search: 'Sök i text, motpart och referens',
		lines: (count: string) => `Rader (${count})`,
		empty: 'Inga rader att göra. Läs in ett kontoutdrag för att få fler.',
		noMatch: 'Inga rader matchar.',
		day: 'Dag',
		amount: 'Belopp',
		text: 'Text',
		state: 'Läge',
		balance: 'Saldo efter',
		counterparty: 'Motpart',
		reference: 'Referens',
		left: 'Kvar att göra',
		ofStatement: (row: number) => `Rad ${row} i filen`,
		choosePrompt: 'Välj en rad i listan.',
		acceptAll: (count: number) =>
			count === 1 ? 'Godkänn 1 säkert förslag' : `Godkänn ${count} säkra förslag`,
		acceptAllHelp:
			'Ett förslag är säkert när raden knappast kan vara något annat: en verifikation med samma belopp nära dagen, en faktura som raden nämner, eller en rad som alltid har bokförts på samma sätt.',
		acceptedAll: (done: number) => (done === 1 ? '1 rad är klar.' : `${done} rader är klara.`),
		acceptedSome: (done: number, failed: number) =>
			`${done} rader är klara. ${failed} förslag gick inte att godkänna; de står kvar.`,
		accepting: 'Godkänner …',
		doneHeading: 'Det här är raden i bokföringen',
		how: {
			voucher: 'Avprickad mot verifikation',
			entered: 'Bokförd från raden',
			payment: 'Betalning av fakturor',
			struck: 'Struken'
		},
		unposted: 'preliminär',
		takeBack: 'Ta tillbaka',
		takeBackOf: (what: string) => `Ta tillbaka: ${what}`,
		takeBackHelp:
			'Verifikationen eller betalningen ligger kvar i bokföringen när något tas tillbaka.',
		tookBack: 'Taget tillbaka. Raden är att göra igen.',
		suggestions: 'Förslag',
		noSuggestions: 'Inget förslag för den här raden.',
		accept: 'Godkänn',
		acceptOf: (what: string) => `Godkänn: ${what}`,
		accepted: 'Raden är klar.',
		certain: 'Säkert',
		kinds: {
			voucher: 'Verifikation som finns',
			invoice: 'Betalning av kundfaktura',
			'supplier-invoice': 'Betalning av leverantörsfaktura',
			transfer: 'Överföring mellan egna konton',
			history: 'Som tidigare'
		},
		transferWith: (account: string) => `Den andra raden finns på ${account}.`,
		history: (times: number, of: number) =>
			of === 1
				? 'En rad med samma text har bokförts så här.'
				: `Rader med samma text har bokförts så här ${times} av ${of} gånger.`,
		by: {
			reference: 'referensen står i raden',
			number: 'fakturanumret står i raden',
			name: 'namnet stämmer',
			account: 'mottagarens konto stämmer',
			amount: 'beloppet stämmer'
		},
		rounding: (amount: string) => `Öresavrundning ${amount}`,
		exchange: (amount: string) => `Kursdifferens ${amount}`,
		open: (amount: string) => `obetalt ${amount}`,
		needsIssue: 'Betalningar av fakturor bokförs av den som får registrera betalningar.',
		ways: {
			enter: 'Bokför',
			existing: 'Verifikation som finns',
			invoices: 'Fakturor',
			strike: 'Ska inte bokföras'
		},
		waysLabel: 'Vad raden är',
		enterHelp:
			'Raden på bankkontot är ifylld. Fyll i motkontot, eller använd snabbraden eller en mall. Verifikationen sparas och prickas av mot raden i ett steg.',
		existingHelp:
			'Sök upp verifikationen som raden är. Beloppet på bankkontot i verifikationen ska vara radens.',
		invoicesHelp:
			'Välj de fakturor som betalningen gäller. Öresavrundning räknas ut av programmet.',
		invoiceSearch: 'Sök faktura eller namn',
		noOpenInvoices: 'Inga obetalda fakturor matchar.',
		invoice: 'Faktura',
		party: 'Namn',
		due: 'Förfaller',
		openAmount: 'Obetalt',
		chooseInvoice: (number: string) => `Välj faktura ${number}`,
		chosenSum: (chosen: string, left: string) => `Valt ${chosen} av radens ${left}`,
		enterPayment: 'Bokför betalningen',
		strikeHelp:
			'En rad som inte ska bokföras, till exempel en rättelse från banken som tar ut en annan rad, stryks med en orsak. Den står kvar i avstämningen som struken.',
		reason: 'Orsak',
		strike: 'Stryk raden',
		struck: 'Raden är struken.',
		invoiceSideLabel: 'Fakturor från',
		invoiceSides: { customers: 'Kunder', suppliers: 'Leverantörer' },
		foreignLeftOut:
			'Fakturor i annan valuta visas inte här. Registrera betalningen på fakturan, och pricka sedan av raden mot verifikationen.',
		partAmount: (number: string) => `Belopp för faktura ${number}`,
		finder: {
			find: 'Sök verifikation',
			standing: 'Verifikationer med radens belopp:',
			found: 'Verifikationer som matchar:',
			choose: 'Pricka av',
			chooseOf: (voucher: string) => `Pricka av mot ${voucher}`
		},
		change: 'Ändra först',
		changeOf: (what: string) => `Ändra först: ${what}`,
		more: 'Visa fler rader',
		lineHeading: 'Raden',
		part: 'Består av',
		entryLines: 'Kontering',
		hasSuggestion: 'Förslag',
		accountOf: (number: string, name: string) => `Bokförs på ${number} ${name}`,
		hiddenAccount: 'dolt',
		accountDialog: {
			newTitle: 'Nytt bankkonto',
			editTitle: 'Ändra bankkonto',
			description: 'Ett konto hos en bank, och vilket konto i bokföringen det är.',
			name: 'Namn',
			nameHelp: 'Till exempel Företagskonto.',
			bookAccount: 'Konto i bokföringen',
			bookAccountHelp:
				'Kontot som bankkontot bokförs på, till exempel 1930. Det kan inte bytas när kontoutdrag har lästs in.',
			noAccount: 'Inget konto matchar.',
			accountMissing: 'Välj ett konto i bokföringen.',
			bankName: 'Bank',
			number: 'Kontonummer eller IBAN',
			numberHelp: 'Används för att känna igen kontot i bankens filer.',
			hidden: 'Dölj bankkontot',
			saved: 'Bankkontot är sparat.',
			remove: 'Ta bort',
			removed: 'Bankkontot är borttaget.'
		},
		import: {
			title: 'Läs in kontoutdrag',
			intro:
				'Välj filen som du har hämtat i internetbanken (CSV, Excel eller ISO 20022), eller klistra in raderna. Du får se vad som skulle läsas in innan något sparas, och ingenting bokförs av inläsningen.',
			choose: 'Välj fil',
			chooseOther: 'Välj en annan fil',
			dropHelp: 'eller släpp filen var som helst på sidan.',
			dropNow: 'Släpp filen för att läsa den.',
			paste: 'Klistra in rader',
			pasteHelp: 'Markera raderna i internetbanken, kopiera dem och klistra in dem här.',
			pasteLook: 'Granska raderna',
			pastedName: 'inklistrat.txt',
			checking: 'Läser filen …',
			file: 'Fil',
			kind: 'Slag',
			kinds: {
				table: 'Tabell (CSV eller inklistrade rader)',
				workbook: 'Excel',
				camt: 'ISO 20022 (camt)',
				unknown: 'Okänt'
			},
			bank: 'Bank',
			accountInFile: 'Konto enligt filen',
			period: 'Period',
			periodValue: (from: string, to: string) => `${from} till ${to}`,
			opening: 'Saldo före',
			closing: 'Saldo efter',
			linesLabel: 'Rader',
			linesValue: (lines: number, fresh: number, known: number) =>
				`${lines} i filen, ${fresh} nya, ${known} finns redan`,
			moneyIn: 'In',
			moneyOut: 'Ut',
			stops: 'Det här hindrar inläsningen',
			confirm: 'Det här behöver du bekräfta',
			remarks: 'Bra att veta',
			row: (row: number) => `rad ${row}`,
			rowHeading: 'Rad',
			noAnswer:
				'Servern svarade inte. Kontoutdraget kan ändå ha lästs in: försök igen, så läses det inte in två gånger.',
			moreFindings: (count: number) => `Och ${count} till.`,
			columns: 'Vilken kolumn är vilken?',
			columnsHelp:
				'Välj för varje kolumn vad den innehåller. Valet sparas på bankkontot till nästa gång.',
			column: (number: number) => `Kolumn ${number}`,
			roles: {
				'': 'Används inte',
				date: 'Dag',
				text: 'Text',
				amount: 'Belopp',
				paid_in: 'Insättning',
				paid_out: 'Uttag',
				balance: 'Saldo',
				counterparty: 'Motpart',
				reference: 'Referens',
				value_date: 'Valutadag',
				bank_id: 'Bankens id'
			},
			missing: {
				date: 'Peka ut kolumnen med dagen.',
				amount: 'Peka ut kolumnen med beloppet, eller kolumnerna med insättning och uttag.'
			},
			lookAgain: 'Läs om med de här kolumnerna',
			firstLines: 'De nya raderna',
			firstLinesMore: (shown: number, all: number) => `De första ${shown} av ${all} visas.`,
			confirmBox: 'Jag har sett det som ska bekräftas, och det stämmer.',
			readIn: (count: number) => (count === 1 ? 'Läs in 1 rad' : `Läs in ${count} rader`),
			reading: 'Läser in …',
			done: (count: number, number: number) =>
				count === 1
					? `1 rad är inläst (kontoutdrag ${number}).`
					: `${count} rader är inlästa (kontoutdrag ${number}).`,
			toLines: 'Till raderna',
			changed: 'Något har ändrats sedan filen granskades, så den har lästs om. Se över den igen.',
			statements: 'Inlästa kontoutdrag',
			noStatements: 'Inget kontoutdrag är inläst för kontot.',
			number: 'Nr',
			readAt: 'Inläst',
			known: 'Fanns redan',
			findings: {
				'bank.not-a-statement':
					'Filen är inget kontoutdrag som går att läsa: varken en tabell, en Excel-fil eller ISO 20022.',
				'bank.is-pdf': 'Filen är en PDF. Hämta kontoutdraget som CSV eller Excel i internetbanken.',
				'bank.old-workbook':
					'Filen är en Excel-fil av det gamla slaget (.xls). Spara den som .xlsx eller CSV.',
				'bank.too-large': 'Filen är för stor.',
				'bank.damaged': 'Filen är skadad eller avklippt.',
				'bank.unsupported': 'Filen är av ett slag som inte läses.',
				'bank.layout-unknown':
					'Det går inte att avgöra vilken kolumn som är vilken. Peka ut dem nedan.',
				'bank.no-lines': 'Filen innehåller inga transaktioner.',
				'bank.layout-guessed':
					'Kolumnerna har avgjorts efter innehållet, eftersom filen saknar kända rubriker. Kontrollera nedan att de stämmer.',
				'bank.row-unreadable': (detail: string) =>
					`En rad har en dag eller ett belopp som inte går att läsa: ${detail}`,
				'bank.amount-rounded': (detail: string) =>
					`Ett belopp har fler än två decimaler och har avrundats: ${detail}`,
				'bank.balance-broken': (detail: string) =>
					`Saldot följer inte av raderna. Skillnaden är ${detail}.`,
				'bank.amount-in-other-currency': (detail: string) =>
					`En post är i en annan valuta än kontot: ${detail}`,
				'bank.format-untried':
					'Formatet är inte provat med en fil från banken själv. Se över raderna extra noga.',
				'bank.rows-skipped': (detail: string) =>
					`Rader utan transaktion har hoppats över: ${detail}.`,
				'bank.dates-out-of-order': 'Raderna låg inte i datumordning och har sorterats.',
				'bank.several-accounts': 'Filen innehåller flera konton.',
				'bank.entry-not-booked': (detail: string) =>
					`En post är inte bokförd hos banken (status ${detail}).`,
				'bank.parts-differ': 'Delarna av en post summerar inte till posten.',
				'bank.account-unclear':
					'Filen innehåller flera konton, och inget av dem är känt som det här bankkontot.',
				'bank.wrong-account': (detail: string) =>
					`Filen hör till ett annat av företagets bankkonton: ${detail}`,
				'bank.other-currency': (detail: string) =>
					`Filen är i en annan valuta än företagets: ${detail}`,
				'bank.nothing-new': 'Alla rader i filen är redan inlästa.',
				'bank.account-differs': (detail: string) =>
					`Filen anger ett konto som inte är känt som det här bankkontot: ${detail}`,
				'bank.new-in-read-period': (detail: string) =>
					`Nya rader ligger på dagar som ett tidigare kontoutdrag redan täckte: ${detail}.`,
				'bank.gap': (detail: string) =>
					`Saldot före den första nya raden är inte saldot efter den senast inlästa: ett kontoutdrag kan saknas emellan. Skillnaden är ${detail}.`,
				'bank.known-lines': (detail: string) => `Rader som redan är inlästa hoppas över: ${detail}.`
			}
		},
		reconciliation: {
			title: 'Bankavstämning',
			intro: 'Bankens saldo mot bokföringens en viss dag, och vad som förklarar skillnaden.',
			date: 'Dag',
			dateHelp: 'Tomt: dagen för den senast inlästa raden.',
			atBank: (date: string) => `Saldo enligt banken ${date}`,
			inBooks: (date: string) => `Saldo enligt bokföringen ${date}`,
			difference: 'Skillnad (bokföringen minus banken)',
			noBank: 'Inget kontoutdrag som säger bankens saldo är inläst för den här dagen.',
			agrees: 'Banken och bokföringen stämmer överens.',
			explained: 'Skillnaden förklaras av',
			beforeFirst: (date: string) => `Skillnad före första inlästa raden ${date}`,
			booksOnly: 'I bokföringen men inte hos banken',
			bankOnly: 'Hos banken men inte i bokföringen',
			lines: (count: number) => (count === 1 ? '1 rad' : `${count} rader`),
			vouchers: (count: number) => (count === 1 ? '1 verifikation' : `${count} verifikationer`),
			unread: 'Rörelser hos banken som inte är inlästa',
			unexplained: 'Oförklarat',
			states: { todo: 'Att göra', struck: 'Struken', later: 'Bokförd senare' },
			atBankLater: 'Hos banken senare',
			voucher: 'Ver.nr',
			sum: 'Summa',
			cut: (shown: number, all: number) => `De första ${shown} av ${all} visas. PDF:en har alla.`
		}
	},
	systemDocumentation: {
		title: 'Systemdokumentation',
		intro:
			'Beskrivningen av hur företagets bokföring är upplagd, som bokföringslagen kräver. Programmet skriver den ur det som finns i bokföringen, och sparar en version när verifikationer bokförs första gången och när ett räkenskapsår avslutas.',
		show: 'Visa',
		asNow: 'Som den är nu',
		versionOption: (number: number, when: string, reason: string) =>
			`Version ${number}, ${when} (${reason})`,
		reasons: {
			posting: 'vid bokföring',
			'year-closed': 'vid årsavslut',
			request: 'på begäran'
		},
		state: {
			none: 'Ingen version är sparad än. Programmet sparar en när verifikationer bokförs första gången.',
			same: (number: number, when: string) =>
				`Det här är det som sparades som version ${number} den ${when}.`,
			changed: (number: number, when: string) =>
				`Dokumentationen har ändrats sedan version ${number} sparades den ${when}.`,
			version: (number: number, when: string, by: string, reason: string) =>
				`Version ${number}, sparad ${when}${by ? ` av ${by}` : ''} ${reason}. En sparad version ändras inte.`
		},
		keep: 'Spara som ny version',
		kept: (number: number) => `Sparad som version ${number}.`,
		showNow: 'Visa som den är nu',
		noVersion: 'Den versionen finns inte.',
		contents: 'Innehåll',
		tableOf: (section: string) => `Tabell i avsnittet ${section}`,
		notes: {
			title: 'Företagets egna uppgifter',
			intro:
				'Det som programmet inte kan veta: vem som sköter bokföringen, var säkerhetskopior och pappersunderlag förvaras och vilka andra system som lämnar uppgifter till bokföringen. Texten visas i dokumentationen, på platsen som står under varje fält.',
			where: (section: string) => `Visas i avsnitt ${section}.`,
			left: (count: number) => (count === 1 ? '1 tecken kvar' : `${count} tecken kvar`),
			tooLong: (over: number) =>
				over === 1 ? 'Texten är 1 tecken för lång.' : `Texten är ${over} tecken för lång.`,
			save: 'Spara uppgifterna',
			saved: 'Uppgifterna är sparade.',
			reset: 'Återställ',
			unsaved: 'Det finns ändringar som inte är sparade.',
			readOnly: 'Uppgifterna ändras av en administratör eller redovisare.',
			conflict: 'Någon annan har ändrat uppgifterna under tiden. Läs om och gör ändringen igen.'
		}
	},
	sieExport: {
		title: 'SIE-export',
		intro:
			'Här tar du ut bokföringen för ett räkenskapsår som en SIE-fil, till exempel till revisorn, redovisningsbyrån eller ett annat program. Filen följer SIE-formatet, utgåva 4C. Inget ändras i bokföringen.',
		noYears: 'Företaget har inga räkenskapsår upplagda än.',
		year: 'Räkenskapsår',
		type: 'Vad filen ska innehålla',
		types: {
			'4': {
				name: 'Allt, med verifikationerna (typ 4)',
				holds: 'Kontoplan, saldon och alla verifikationer. Välj den här för att flytta bokföringen.'
			},
			'1': {
				name: 'Årssaldon (typ 1)',
				holds: 'Kontoplan med ingående och utgående saldon och årets resultat.'
			},
			'2': {
				name: 'Periodsaldon (typ 2)',
				holds: 'Som typ 1, och dessutom förändringen månad för månad.'
			},
			'3': {
				name: 'Objektsaldon (typ 3)',
				holds: 'Som typ 2, och dessutom saldon per kostnadsställe, projekt och andra objekt.'
			}
		},
		preliminary: 'Ta med preliminära verifikationer',
		toldTitle: 'Det här kommer med i filen',
		period: (start: string, end: string) => `Räkenskapsåret ${start} – ${end}.`,
		previous: (start: string, end: string) =>
			`Saldon för året före, ${start} – ${end}, som jämförelse.`,
		accounts: (count: number) => (count === 1 ? '1 konto.' : `${count} konton.`),
		vouchers: (count: number) => (count === 1 ? '1 verifikation.' : `${count} verifikationer.`),
		voided: (count: number) =>
			count === 1
				? ' 1 av dem är makulerad och skrivs utan rader, så att nummerserien är obruten.'
				: ` ${count} av dem är makulerade och skrivs utan rader, så att nummerserien är obruten.`,
		preliminaryOut: (count: number) =>
			count === 1
				? '1 preliminär verifikation i året kommer inte med.'
				: `${count} preliminära verifikationer i året kommer inte med.`,
		preliminaryIn: (count: number) =>
			count === 1
				? '1 preliminär verifikation kommer med, utan nummer.'
				: `${count} preliminära verifikationer kommer med, utan nummer.`,
		objects: (count: number) => (count === 1 ? '1 objekt.' : `${count} objekt.`),
		replacedTitle: 'Några tecken går inte att skriva i en SIE-fil',
		replaced: (count: number) =>
			count === 1
				? '1 tecken finns inte i SIE-formatets teckenuppsättning och skrivs som ett frågetecken.'
				: `${count} tecken finns inte i SIE-formatets teckenuppsättning och skrivs som frågetecken.`,
		remarks: {
			'sie-export.opening-not-zero': {
				title: 'De ingående saldona summerar inte till noll',
				text: (amount: string) =>
					`Skillnaden är ${amount}. Det beror oftast på att resultatet för ett tidigare år inte är överfört till eget kapital. Ett annat program kan vägra läsa filen.`
			},
			'sie-export.year-open': {
				title: 'Räkenskapsåret är inte avslutat',
				text: () => 'Filen visar bokföringen som den är nu. Den kan ändras tills året avslutas.'
			}
		},
		get: 'Hämta filen',
		help: 'SIE-filer slutar på .se och är skrivna med den teckenuppsättning som formatet kräver. De ser därför konstiga ut om de öppnas i en textredigerare.',
		toImport: 'Till SIE-importen'
	},
	sie: {
		title: 'SIE-import',
		intro:
			'Här läser du in bokföring från ett annat program, eller verifikationer från till exempel ett löneprogram. SIE typ 1–4 enligt format 4C kan läsas. Filen granskas först, och inget ändras förrän du väljer att importera.',
		choose: 'Välj SIE-filer',
		chooseOther: 'Välj andra filer',
		dropHelp:
			'Eller släpp filerna var som helst på sidan. En SIE-fil slutar oftast på .se eller .si. Har du flera räkenskapsår väljer du alla filerna på en gång.',
		dropNow: 'Släpp filerna här',
		tooLarge: (size: string) => `Filen är för stor. Högst ${size}.`,
		checking: 'Filen granskas …',
		reviewTitle: (name: string) => `Granskning av ${name}`,
		into: (company: string, hasVouchers: boolean) =>
			hasVouchers
				? `Importen går till ${company}, som redan har verifikationer.`
				: `Importen går till ${company}, som inte har några verifikationer än.`,
		useNumber: (number: string) => `Använd organisationsnumret ${number}`,
		numberMissing:
			'Företaget här saknar organisationsnummer. Du kan ta det som står i filen, så kontrolleras nästa fil mot det.',
		numberSet: 'Organisationsnumret är sparat.',
		moreYears: (start: string, end: string) =>
			`Filen gäller räkenskapsåret ${start} – ${end}. Senare år läser du in med fler filer. Varje fil kontrolleras mot året före.`,
		queue: {
			title: 'Filer att importera',
			help: 'Filerna granskas och importeras en i taget, det äldsta året först. Dina val följer med till nästa fil.',
			file: 'Fil',
			year: 'Räkenskapsår',
			state: 'Läge',
			noYear: 'Anges inte',
			states: { waiting: 'Väntar', current: 'Granskas', done: 'Importerad' },
			doneAs: (number: number) => `Importerad som import ${number}`,
			reasons: {
				'other-company': 'Utelämnad: filen har ett annat organisationsnummer.',
				'same-year': 'Utelämnad: det finns en annan fil för samma räkenskapsår.',
				'year-missing': 'Utelämnad: räkenskapsåret före saknas bland filerna.',
				'too-large': 'Utelämnad: filen är för stor.',
				unreadable: 'Utelämnad: filen går inte att läsa.'
			},
			none: 'Ingen av filerna kan importeras. Se varför i listan.',
			next: (name: string) => `Import klar. Nu granskas ${name}.`,
			allDone: (count: number) => `${count} filer är importerade`
		},
		verdict: {
			title: 'Saldon',
			agrees: 'Saldona stämmer med filen',
			agreesBody: (count: number) =>
				count === 1
					? 'Det enda kontot med saldo i filen får samma saldo här.'
					: `Alla ${count} konton med saldo i filen får samma saldo här. Det gäller både utgående balanser och årets resultat.`,
			differs: (count: number) =>
				count === 1 ? '1 konto avviker från filen' : `${count} konton avviker från filen`,
			differsBody: (compared: number) =>
				`Av ${compared} konton som har jämförts. Verifikationerna i filen ger andra saldon än dem som filen anger, och bokföringen här får det som verifikationerna ger. Kontrollera kontona i det gamla programmet innan du importerar.`,
			fromBalances: 'Saldona tas från filen',
			fromBalancesBody:
				'Filen har inga verifikationer för året, så saldona läses in som de står i filen.',
			notInFile: 'Det går inte att kontrollera saldona',
			notInFileBody:
				'Filen har inga utgående saldon. Jämför saldobalansen med det gamla programmet efter importen.',
			differences: 'Konton som avviker',
			difference: 'Skillnad',
			moreDifferences: (count: number) => `Ytterligare ${count} konton visas inte.`,
			opening: {
				agrees: 'Ingående balans stämmer med det som står här.',
				differs: (count: number) =>
					count === 1
						? 'Ingående balans avviker från det som står här på 1 konto.'
						: `Ingående balans avviker från det som står här på ${count} konton.`,
				fromFile: 'Ingående balans tas från filen. Det finns inget här att jämföra den med.',
				notInFile: 'Filen har ingen ingående balans.'
			}
		},
		left: {
			title: 'Det som inte följer med',
			all: 'Allt i filen läses in.',
			allElse: 'Allt annat i filen läses in.',
			changed: (added: number, removed: number, program: string) =>
				`${added === 1 ? '1 rad lades till' : `${added} rader lades till`} och ${removed === 1 ? '1 togs bort' : `${removed} togs bort`} i verifikationer i ${program || 'det andra programmet'} efter att de registrerades. Bokföringen här får verifikationerna som de blev. Ändringarna finns kvar i filen, som sparas som underlag.`,
			what: {
				budget: (count: number) => `Budget (${count} belopp).`,
				'object-balances': (count: number) =>
					`Balanser per objekt, till exempel kostnadsställe (${count} belopp).`,
				'object-periods': (count: number) => `Periodsaldon per objekt (${count} belopp).`,
				quantities: (count: number) => `Kvantiteter på verifikationsrader (${count} rader).`
			},
			record: (record: string, count: number) =>
				count === 1
					? `Posten ${record}, som inte finns i SIE typ 1–4.`
					: `Posten ${record}, som inte finns i SIE typ 1–4 (${count} gånger).`
		},
		effects: {
			balances: 'påverkar saldon',
			numbering: 'gäller numreringen',
			none: 'påverkar inte bokföringen'
		},
		findingCount: (count: number) => `(${count} st)`,
		getFindings: 'Ladda ned anmärkningarna (CSV)',
		findingsFile: 'anmärkningar',
		findingsHead: ['Vikt', 'Verkan', 'Anmärkning', 'Gäller', 'Rad i filen', 'Kod'],
		weights: { stops: 'Stoppar importen', confirm: 'Ska bekräftas', remark: 'Bra att veta' },
		file: {
			title: 'Filen',
			program: 'Skriven av',
			written: 'Skriven den',
			type: 'SIE-typ',
			company: 'Företag',
			organisationNumber: 'Organisationsnummer'
		},
		plan: {
			title: 'Det som läses in',
			years: 'Räkenskapsår',
			vouchers: 'Verifikationer',
			balanceVouchers: 'Verifikationer för balanser',
			balanceVouchersHelp:
				'Ingående balanser, och år som filen bara har saldon för, blir verifikationer i en egen serie.',
			balanceEntries: 'Balansverifikationer',
			balanceEntry: (rows: number, amount: string) =>
				rows === 1 ? `1 rad, ${amount}` : `${rows} rader, ${amount}`,
			origins: {
				opening: 'Ingående balans',
				year: 'Årets saldon',
				month: 'Månadens saldon',
				result: 'Omföring av årets resultat'
			},
			accounts: 'Konton i filen',
			newAccounts: 'Nya konton här',
			hiddenAccounts: (count: number) =>
				count === 1
					? 'varav 1 som inte används i filen och blir dolt'
					: `varav ${count} som inte används i filen och blir dolda`,
			shownAccounts: (count: number) =>
				count === 1
					? '1 dolt konto används i filen och visas igen.'
					: `${count} dolda konton används i filen och visas igen.`,
			hiddenHelp:
				'Ett dolt konto föreslås inte när du väljer konto. Du visar det igen i kontoplanen.',
			otherNames: (count: number) =>
				count === 1
					? '1 konto heter något annat här och behåller sitt namn'
					: `${count} konton heter något annat här och behåller sina namn`,
			otherNamesCaption: 'Konton med andra namn',
			here: 'Här',
			inFile: 'I filen'
		},
		choices: {
			title: 'Val',
			kind: 'Vad är det för fil?',
			reasons: {
				balances: 'Förvalt: filen har saldon, som bara finns i en fil med ett företags bokföring.',
				'no-balances': 'Förvalt: filen har inga saldon, bara verifikationer.'
			},
			books: 'Företagets bokföring',
			booksHelp:
				'För en flytt hit från ett annat program. Verifikationerna blir bokförda med sina gamla nummer.',
			vouchers: 'Verifikationer från ett annat system',
			vouchersHelp:
				'Till exempel från ett löneprogram. Verifikationerna blir preliminära och får nummer när de bokförs.',
			encoding: 'Teckenkod',
			encodingKnown: (encoding: string) => `Teckenkod: ${encoding}. Den är säker.`,
			encodings: {
				cp437: 'PC8 (CP437), enligt SIE',
				'utf-8': 'UTF-8',
				'windows-1252': 'Windows-1252'
			},
			samples: 'Så läses texten i filen:',
			seriesCaption: 'Verifikationsserier',
			seriesInFile: 'Serie i filen',
			noSeries: '(utan namn)',
			seriesHere: 'Serie här',
			seriesHereFor: (series: string) => `Serie här för ${series}`,
			count: 'Antal',
			numbers: 'Nummer',
			gaps: (gaps: string) => `Saknas i filen: ${gaps}`,
			renumbered: 'Numreras om. Det gamla numret sparas på verifikationen.',
			numberedLater: 'Får nummer vid bokföring',
			newSeries: 'ny',
			differenceAccount: (amount: string) => `Konto för skillnaden ${amount} i ingående balans`,
			differenceHelp:
				'Ingående balanser ska ta ut varandra. Oftast är skillnaden förra årets resultat, som inte är omfört. Det hör till eget kapital, konto 2099 i ett aktiebolag.',
			lockDate: 'Lås bokföringen till och med',
			lockDateHelp:
				'Inget kan läggas till eller ändras till och med den dagen. Låset kan inte hävas, eftersom bokföringslagen kräver att bokförda verifikationer inte går att ändra. Välj en tidigare dag om året inte är avslutat och du ska fortsätta i det här.',
			redate: (count: number, day: string) =>
				count === 1
					? `Datera 1 verifikation i en bokförd period till ${day}`
					: `Datera ${count} verifikationer i en bokförd period till ${day}`,
			redateHelp: 'Det gamla datumet skrivs i verifikationens text.',
			checkAgain: 'Granska med de nya valen'
		},
		stopsTitle: 'Filen kan inte importeras som den är',
		confirmTitle: 'Det här behöver du ta ställning till',
		confirm: 'Jag har kontrollerat detta, och det ska importeras så.',
		confirmFirst: 'Kryssa i att du har kontrollerat det som står ovan.',
		remarksTitle: 'Bra att veta',
		onLine: (line: number) => `rad ${line}`,
		more: (count: number) =>
			count === 1 ? 'Ytterligare 1 visas inte.' : `Ytterligare ${count} visas inte.`,
		import: 'Importera',
		noUndo: 'Importen kan inte ångras.',
		noUndoTry:
			'Var det bara ett prov kan organisationens administratör ta bort hela företaget efteråt, under Alla företag.',
		changedFirst: 'Du har ändrat valen. Granska filen igen innan du importerar.',
		dialogTitle: 'Importera bokföringen?',
		dialogBody: (vouchers: number, date: string) =>
			`${vouchers === 1 ? '1 verifikation blir bokförd' : `${vouchers} verifikationer blir bokförda`}${date ? `, och bokföringen låses till och med ${date}` : ''}. Det kan inte ångras. Är du osäker kan du prova i ett eget företag först.`,
		importing: 'Importen pågår …',
		importingHelp:
			'Det kan ta några minuter för ett stort företag. Under tiden får ingen annan svar från företaget. Låt sidan vara öppen.',
		noAnswer:
			'Svaret från servern kom inte fram. Importen kan ändå ha gjorts. Välj Importera igen: samma import görs inte två gånger.',
		planChanged: 'Bokföringen har ändrats sedan filen granskades. Här är en ny granskning.',
		done: (number: number) => `Import ${number} är klar`,
		doneBooks: (vouchers: number, accounts: number) =>
			`${vouchers === 1 ? '1 verifikation är bokförd' : `${vouchers} verifikationer är bokförda`} och ${accounts === 1 ? '1 konto är upplagt' : `${accounts} konton är upplagda`}.`,
		doneVouchers: (vouchers: number) =>
			vouchers === 1
				? '1 preliminär verifikation är inlagd.'
				: `${vouchers} preliminära verifikationer är inlagda.`,
		next: {
			vouchers: 'Se verifikationerna',
			trialBalance: 'Jämför saldobalansen med det gamla programmet',
			check: 'Kontrollera bokföringen',
			vatBoxes: 'Granska momsrutorna för kontona',
			nextYear:
				'Har du fler räkenskapsår? Välj deras filer ovan. Varje fil kontrolleras mot året före.'
		},
		importsTitle: 'Gjorda importer',
		importsCaption: 'SIE-importer, senaste först',
		noImports: 'Inget är importerat än.',
		number: 'Nr',
		time: 'Tid',
		by: 'Av',
		kind: 'Slag',
		kinds: { books: 'Bokföring', vouchers: 'Verifikationer' },
		year: 'Räkenskapsår',
		series: 'Serier och nummer',
		getFile: (name: string) => `Hämta ${name}`,
		origin: {
			import: 'Importerad',
			importNumber: (number: number) => `SIE-import ${number}`,
			voucher: 'Nummer i filen',
			balances: 'balanser i filen',
			entered: 'Registrerad där',
			enteredBy: 'Registrerad där av'
		},
		objects: 'Objekt',
		startTitle: 'Kom igång',
		start:
			'Företaget har inga verifikationer än. Har det bokföring i ett annat program kan du flytta hit den med en SIE-fil: kontoplan, balanser och verifikationer. Annars börjar du med en kontoplan.',
		startImport: 'Importera från SIE',
		startChart: 'Välj kontoplan',
		unknownFinding: 'Något som den här klienten inte känner till.',
		findings: {
			'sie.not-a-sie-file': 'Filen är ingen SIE-fil av typ 1–4.',
			'sie.type-unknown': 'SIE-typen kan inte läsas. Det ska vara typ 1–4.',
			'sie.cut-short': 'Filen är avbruten. Slutet saknas.',
			'sie.checksum-wrong':
				'Filens kontrollsumma stämmer inte. Innehållet kan ha ändrats sedan filen skrevs.',
			'sie.line-too-long': 'En rad är orimligt lång.',
			'sie.text-too-long': 'En text är orimligt lång.',
			'sie.record-malformed': 'En rad går inte att tolka.',
			'sie.row-outside-voucher': 'En rad hör inte till någon verifikation.',
			'sie.date-invalid': 'Ett datum går inte att tolka.',
			'sie.amount-invalid': 'Ett belopp går inte att tolka.',
			'sie.amount-too-large': 'Beloppen är större än vad som går att bokföra.',
			'sie.control-characters': 'Filen innehåller styrtecken. De läses inte in.',
			'sie.quote-unclosed':
				'Ett citattecken saknar sin andra hälft. Texten läses till radens slut.',
			'sie.object-list-odd': 'En objektlista har ett objekt utan nummer. Det läses inte in.',
			'sie.read-before': 'Filen är märkt som redan inläst i ett annat program (#FLAGGA 1).',
			'sie.budget-not-read': 'Budgeten i filen läses inte in.',
			'sie.changed-rows':
				'Verifikationer har ändrats i det andra programmet. De läses in som de blev. Rader som lades till / togs bort:',
			'sie.unknown-record': 'En sorts rad finns inte i SIE typ 1–4 och läses inte in.',
			'sie.year-unreadable': 'Ett räkenskapsår går inte att tolka.',
			'sie.account-twice': 'Ett konto finns två gånger i filen. Det första namnet används.',
			'sie.account-type-unknown': 'Kontotypen är okänd. Den tas från kontonumret i stället.',
			'sie.currency-differs': 'Filen är i en annan valuta än företagets.',
			'sie.organisation-differs': 'Filen har ett annat organisationsnummer än företaget här.',
			'sie.imported-before': 'Den här filen är redan importerad.',
			'sie.series-invalid':
				'En seriekod kan inte användas. Den består av högst åtta bokstäver (A–Z) och siffror.',
			'sie.series-taken-twice': 'Två serier i filen kan inte bli samma serie här.',
			'sie.series-not-here':
				'Serien finns inte här. Lägg upp den i inställningarna eller välj en annan.',
			'sie.series-numbers-used': 'Serien har redan verifikationer med de numren här.',
			'sie.series-renamed': 'En serie får en annan kod här.',
			'sie.series-renumbered': 'Numren i en serie kan inte behållas. Verifikationerna numreras om.',
			'sie.account-not-declared':
				'Ett konto används i filen men beskrivs inte där och finns inte här.',
			'sie.account-unknown': 'Kontot för skillnaden finns varken här eller i kontoplanen.',
			'sie.account-is-heading': 'Kontot är ett rubrikkonto här och kan inte bokföras på.',
			'sie.account-in-other-currency': 'Kontot har en annan valuta här.',
			'sie.reporting-code-not-read': 'En SRU-kod kan inte tolkas här och läses inte in.',
			'sie.dimension-not-read': 'En sorts objekt har ett ogiltigt nummer och läses inte in.',
			'sie.voucher-not-balanced': 'Verifikationen går inte jämnt upp.',
			'sie.voucher-without-rows': 'Verifikationen saknar rader och läses inte in.',
			'sie.voucher-voided':
				'Verifikationer utan rader läses in som makulerade. Numreringen blir obruten och saldona påverkas inte.',
			'sie.date-in-posted-period': 'Verifikationen har ett datum i en bokförd period.',
			'sie.date-outside-year': 'Verifikationen har ett datum utanför räkenskapsåret.',
			'sie.nothing-to-import': 'Det finns inget att läsa in.',
			'sie.year-missing': 'Filen säger inte vilket räkenskapsår den gäller.',
			'sie.year-too-long': 'Räkenskapsåret är längre än 18 månader eller slutar innan det börjar.',
			'sie.year-differs': 'Räkenskapsåret har andra datum här:',
			'sie.year-does-not-follow': 'Räkenskapsåret följer inte på det sista här. Det ska börja',
			'sie.year-has-vouchers':
				'Det finns redan verifikationer i räkenskapsåret här. Ett år kan bara läsas in när det är tomt.',
			'sie.year-before-not-read':
				'Året före läses inte in, eftersom filens saldon för det inte räcker till eller inte går ihop med årets ingående balans. Jämförelsetal saknas då i rapporterna.',
			'sie.balances-do-not-add-up': 'Saldona i filen går inte ihop. Skillnaden är',
			'sie.balance-of-result-account':
				'Ett resultatkonto har en balans i filen. Den läses inte in.',
			'sie.result-of-balance-account':
				'Ett balanskonto har ett resultat i filen. Det läses inte in.',
			'sie.opening-not-balanced':
				'Ingående balanser går inte jämnt upp. Skillnaden läggs på ett konto:',
			'sie.opening-differs':
				'Ingående balans i filen är en annan än den utgående här (filen / här). Saldona här gäller.',
			'sie.closing-differs':
				'Saldona i filen är inte de som dess verifikationer ger. Antal konton som skiljer sig:',
			'sie.voucher-not-ended':
				'En verifikation börjar innan den före är avslutad. Det går inte att säga vilka rader som hör till vilken.',
			'sie.row-dates-differ':
				'Verifikationer har rader med ett annat datum än sitt eget. Raderna får verifikationens datum. Antal:',
			'sie.year-closed': 'Importen bokför i ett räkenskapsår som är avslutat här:',
			'sie.later-vouchers':
				'Det finns redan verifikationer här efter räkenskapsåret. Deras ingående balanser ändras. Året slutar',
			'sie.periods-differ':
				'Periodsaldona stämmer inte med årets. Årets läses in i en verifikation.',
			'sie.result-moved': 'Förra årets resultat förs om till eget kapital, på det årets sista dag:',
			'sie.result-row-missing':
				'Årets resultat är omfört i filen utan att det står på något resultatkonto. Det läses in på',
			'sie.lock-date-invalid':
				'Bokföringen kan inte göras till och med den dagen. Välj en dag i räkenskapsåret, högst i dag.',
			'sie.preliminary-before-lock-date':
				'Det finns preliminära verifikationer här till och med den dagen. Bokför eller ta bort dem först:'
		}
	},
	settings: {
		title: 'Inställningar',
		detailsTitle: 'Företagets uppgifter',
		name: 'Företagets namn',
		defaultSeries: 'Verifikationsserie som föreslås',
		defaultSeriesHelp: 'Serien som en ny verifikation får om ingen annan väljs.',
		deferral: 'Anståndsregel',
		deferralMonth: 'Per månad',
		deferralQuarter: 'Per kvartal',
		deferralHelp:
			'Andra affärshändelser än kontanta får bokföras senast 50 dagar efter utgången av månaden, eller av kvartalet för den som får vänta så länge. Regeln styr vad som räknas som försenat.',
		legalForm: 'Företagsform',
		legalFormOther: 'Annan eller inte vald',
		legalForms: {
			'limited-company': 'Aktiebolag',
			'sole-trader': 'Enskild firma'
		},
		legalFormHelp:
			'Avgör vilken blankett som räkenskapsschemat i deklarationen görs för: INK2R för aktiebolag och NE för enskild firma.',
		layout: 'Rapportuppställning',
		layoutDefault: 'Förvald (efter kontotyp)',
		layoutHelp:
			'Uppställningen bestämmer rubrikerna i balansrapporten och resultatrapporten. Den hör till kontoplanen.',
		vatTitle: 'Moms',
		vatPeriod: 'Momsen redovisas',
		vatPeriods: {
			none: 'Inte alls',
			month: 'Varje månad',
			quarter: 'Varje kvartal',
			year: 'En gång per räkenskapsår'
		},
		vatNotChosen: 'Inte valt',
		vatStart: 'Från och med',
		vatStartHelp:
			'Den första dagen i en månad. Det som är daterat tidigare är redovisat på annat håll. Lämna tomt för det räkenskapsår som pågår.',
		vatAbove40Million: 'Beskattningsunderlaget är över 40 miljoner kronor per år',
		vatAbove40MillionHelp: 'Då ska deklarationen vara inne tidigare.',
		vatSettlementAccount: 'Avräkningskonto för moms',
		vatRoundingAccount: 'Konto för öresutjämning',
		vatAccountDefault: (number: string) => `Lämna tomt för konto ${number}.`,
		saved: 'Inställningarna är sparade.',
		unsaved: 'Det finns ändringar som inte är sparade.',
		reset: 'Återställ',
		changedElsewhere:
			'Någon annan har ändrat företagets uppgifter under tiden. Här är de som de är nu; gör om ändringen.',
		readOnly: 'Uppgifterna ändras av en administratör.',
		fixedTitle: 'Bestämt när bokföringen lades upp',
		fixedHelp: 'De här uppgifterna kan inte ändras i en bokföring som är påbörjad.',
		language: 'Språk',
		swedish: 'Svenska',
		english: 'Engelska',
		chartTemplate: 'Kontoplanen lästes in från',
		seriesTitle: 'Verifikationsserier',
		seriesHelp:
			'En serie numrerar sina verifikationer i en obruten följd. En serie som har lagts till kan inte tas bort.',
		addSeries: 'Lägg till serie',
		addSeriesBody: 'Koden är högst åtta bokstäver och siffror, till exempel B eller LON.',
		code: 'Serie',
		description: 'Beskrivning',
		numbering: 'Numrering',
		perYear: 'Börjar om varje räkenskapsår',
		continuous: 'Löpande utan avbrott',
		isDefault: 'föreslås',
		seriesAdded: (code: string) => `Serien ${code} är tillagd.`
	},
	fiscalYears: {
		title: 'Räkenskapsår',
		intro:
			'Verifikationerna numreras per räkenskapsår. Ett år läggs upp med första och sista dag, och avslutas när allt i det är bokfört.',
		caption: 'Räkenskapsår, äldsta först',
		none: (start: string) =>
			`Inget räkenskapsår är upplagt än. Tills dess räknas åren från dagen då räkenskapsåret börjar (${start}).`,
		year: 'År',
		first: 'Första dag',
		last: 'Sista dag',
		status: 'Läge',
		actions: 'Åtgärder',
		open: 'Upplagt',
		computed: 'Beräknat',
		closed: 'Avslutat',
		closedBy: (who: string) => `av ${who}`,
		computedHelp:
			'Ett beräknat år är inte upplagt: det följer av dagen då räkenskapsåret börjar. Lägg upp året för att bestämma dess sista dag.',
		add: 'Lägg upp räkenskapsår',
		addBody:
			'Året får högst vara 18 månader och ska börja dagen efter det föregående årets sista dag.',
		layUp: 'Lägg upp',
		layUpYear: (key: string) => `Lägg upp räkenskapsåret ${key}`,
		change: 'Ändra sista dag',
		changeYear: (key: string) => `Ändra sista dag för räkenskapsåret ${key}`,
		changeBody:
			'Sista dagen kan flyttas så länge året inte är avslutat och inget är bokfört efter den nya dagen.',
		saved: (key: string, start: string, end: string) =>
			`Räkenskapsåret ${key} är upplagt: ${start} till ${end}.`,
		result: 'Årets resultat',
		resultYear: (key: string) => `Verifikation för årets resultat ${key}`,
		resultBody:
			'Årets resultat räknas fram ur intäkts- och kostnadskontona och förs om till eget kapital med en verifikation daterad årets sista dag. Den är preliminär tills året avslutas.',
		resultAccount: 'Resultatkonto (intäkt eller kostnad)',
		equityAccount: 'Konto för eget kapital',
		resultText: (key: string) => `Årets resultat ${key}`,
		accountMissing: 'Välj ett konto.',
		textMissing: 'Skriv en text.',
		enterResult: 'Registrera verifikationen',
		resultEntered: (key: string) => `Verifikationen för årets resultat ${key} är registrerad`,
		resultEnteredBody: 'Den är preliminär och bokförs när året avslutas.',
		close: 'Avsluta året',
		closeYear: (key: string) => `Avsluta året ${key}`,
		closeTitle: (key: string) => `Avsluta räkenskapsåret ${key}?`,
		closeBody: (end: string) =>
			`Allt till och med ${end} bokförs och året avslutas. Det går inte att ångra, och inget mer kan registreras i året.`,
		closedNow: (key: string, posted: number) =>
			`Räkenskapsåret ${key} är avslutat. ${posted === 1 ? '1 verifikation' : `${posted} verifikationer`} bokfördes.`
	},
	history: {
		title: 'Behandlingshistorik',
		intro:
			'Det som har gjorts med bokföringen, i den ordning det gjordes, med det senaste överst. Historiken förs av programmet och kan inte ändras.',
		caption: 'Behandlingshistorik, senaste först',
		number: 'Nr',
		time: 'Tid',
		signature: 'Signatur',
		kind: 'Händelse',
		text: 'Beskrivning',
		kinds: {
			start: 'Bokföringen lades upp',
			import: 'SIE-import',
			program: 'Programversion',
			settings: 'Inställning',
			account: 'Kontoplan',
			'tax-table': 'Momstabell',
			document: 'Underlag tillagt',
			'document-removed': 'Underlag raderat',
			'document-link': 'Underlag',
			register: 'Register',
			record: 'Sparad handling',
			'record-removed': 'Återtaget',
			template: 'Konteringsmall',
			vat: 'Momsdeklaration',
			lock: 'Bokföring',
			correction: 'Rättelse',
			'fiscal-year': 'Räkenskapsår',
			check: 'Kontroll'
		},
		shownAll: (count: number) => (count === 1 ? '1 händelse.' : `${count} händelser.`),
		shownSome: (count: number) => `De ${count} senaste händelserna visas.`,
		more: 'Visa fler',
		checkTitle: 'Kontroll av bokföringen',
		checkIntro:
			'Kontrollen går igenom att verifikationsnumren är obrutna och att inget som är bokfört, och ingenting i historiken, har ändrats i efterhand. Det som hittas förs in i historiken.',
		check: 'Kontrollera bokföringen',
		nothingFound: 'Kontrollen hittade inga fel',
		nothingFoundBody:
			'Verifikationsnumren är obrutna, och det som är bokfört och historiken är oförändrade.',
		found: (count: number) =>
			count === 1 ? 'Kontrollen hittade 1 fel' : `Kontrollen hittade ${count} fel`,
		showVoucher: 'Visa verifikationen',
		where: (series: string, period: string, number: number) =>
			`(serie ${series}${period ? ` ${period}` : ''}${number ? `, nummer ${number}` : ''})`,
		issues: {
			gap: 'Ett nummer saknas i verifikationsserien.',
			'duplicate-number': 'Ett nummer finns mer än en gång i verifikationsserien.',
			changed: 'En bokförd verifikation har ändrats i efterhand.',
			'head-mismatch': 'Seriens senaste verifikation stämmer inte med det som är antecknat.',
			'counter-mismatch': 'Seriens räknare stämmer inte med verifikationerna.',
			'unknown-series': 'En bokförd verifikation hör till en serie som inte finns.',
			'missing-read-only': 'En bokförd verifikation saknar sin skrivskyddsmarkering.',
			'posted-after-lock-date':
				'En verifikation är bokförd fast den är daterad efter det datum som bokföringen är gjord till.',
			'unposted-before-lock-date': 'En verifikation i en bokförd period är inte bokförd.',
			'correction-without-original':
				'En rättelseverifikation pekar på en verifikation som inte finns.',
			'history-changed': 'Behandlingshistoriken har ändrats i efterhand.',
			'period-mismatch': 'En bokförd verifikation ligger i fel period.',
			'document-changed': 'Uppgifterna om ett underlag stämmer inte med behandlingshistoriken.',
			'document-missing': 'Ett underlag som finns i behandlingshistoriken saknas.',
			'document-link-broken': 'En koppling mellan underlag och verifikation leder ingenstans.',
			'document-file-missing': 'Filen till ett underlag saknas.',
			'document-file-changed': 'Filen till ett underlag har ändrats eller kapats.',
			'vat-return-changed': 'En redovisad momsperiod stämmer inte med behandlingshistoriken.',
			'import-changed': 'En SIE-import stämmer inte med behandlingshistoriken.',
			'record-changed':
				'Det som finns sparat om en faktura eller en betalning stämmer inte med behandlingshistoriken.',
			'record-gap': 'Nummer saknas i en fakturaserie.',
			'record-voucher-broken':
				'En faktura eller en betalning och dess verifikation stämmer inte överens.',
			unknown: 'Ett fel av ett slag som den här klienten inte känner till.'
		}
	},
	posting: {
		title: 'Bokför',
		intro:
			'När en period bokförs får verifikationerna sina nummer och går inte längre att ändra eller ta bort. Det som har blivit fel rättas sedan med en rättelseverifikation.',
		statusTitle: 'Läget',
		overdue: 'Försenat',
		nothingOverdue: 'Inget väntar på att bokföras efter sin tidsgräns.',
		overdueCount: (cash: number, other: number) =>
			(cash + other === 1
				? '1 preliminär verifikation har passerat sin tidsgräns'
				: `${cash + other} preliminära verifikationer har passerat sin tidsgräns`) +
			` (${cash} kontanta, ${other} övriga).`,
		overdueOldest: (date: string) => ` Den äldsta är daterad ${date}.`,
		overdueHelp:
			'Kontanta in- och utbetalningar ska bokföras senast påföljande arbetsdag, övriga affärshändelser så snart det kan ske.',
		doTitle: 'Bokför en period',
		through: 'Bokför till och med',
		dateInvalid: 'Skriv ett datum.',
		showPlan: 'Visa vad som bokförs',
		refusedTitle: 'Det går inte att bokföra till det datumet',
		planEmpty: (date: string) =>
			`Det finns inga preliminära verifikationer till och med ${date}. Perioden låses ändå.`,
		planTotal: (count: number, date: string) =>
			count === 1
				? `1 verifikation bokförs till och med ${date} och får det här numret:`
				: `${count} verifikationer bokförs till och med ${date} och får de här numren:`,
		planCaption: (date: string) => `Vad som bokförs till och med ${date}`,
		period: 'Period',
		count: 'Antal',
		numbers: 'Nummer',
		post: (date: string) => `Bokför till och med ${date}`,
		confirmTitle: (date: string) => `Bokföra till och med ${date}?`,
		confirmBody: (count: number) =>
			`${count === 1 ? '1 verifikation' : `${count} verifikationer`} bokförs och perioden låses. Det går inte att ångra.`,
		confirm: 'Bokför',
		posted: (count: number, date: string) =>
			`${count === 1 ? '1 verifikation' : `${count} verifikationer`} bokfördes. Bokfört till och med ${date}.`,
		planChanged: 'Något har registrerats eller ändrats sedan planen visades. Här är den nya.',
		correct: 'Rätta',
		correctTitle: (voucher: string) => `Rätta verifikation ${voucher}`,
		correctBody:
			'En bokförd verifikation ändras inte. En rättelseverifikation skapas som tar tillbaka den, rad för rad. Den är preliminär tills den bokförs.',
		correctDate: 'Rättelsens datum',
		reason: 'Anledning',
		reasonMissing: 'Skriv varför rättelsen görs.',
		withReplacement: 'Skapa också en kopia av verifikationen att rätta till',
		makeCorrection: 'Skapa rättelsen',
		corrected: 'Rättelseverifikationen är skapad.',
		correctedWithCopy: 'Rättelseverifikationen är skapad. Här är kopian att rätta till.',
		signature: 'Signatur',
		openVoucher: (voucher: string) => `Öppna verifikationen ${voucher}`,
		unposted: 'preliminär'
	},
	quick: {
		label: 'Snabbrad',
		help: 'En hel verifikation på en rad: datum, text och KONTO:BELOPP för varje rad. Minus eller k är kredit, = är det som återstår. Eller /mallnamn och ett belopp för en konteringsmall. Enter lägger raden i tabellen, Ctrl+Enter sparar direkt.',
		placeholder: '15 Hyra januari 5010:12000 1930:=',
		preview: 'Så tolkas raden',
		noText: '(ingen text)',
		keepsDate: 'datumet i tabellen',
		problems: {
			'quick.no-lines': () => 'Raden har inga konteringsrader. Skriv KONTO:BELOPP för varje rad.',
			'quick.account-unknown': (part: string) => `${part}: kontot finns inte.`,
			'quick.account-heading': (part: string) =>
				`${part}: det går inte att bokföra på ett rubrikkonto.`,
			'quick.amount-invalid': (part: string) => `${part}: beloppet går inte att tolka.`,
			'quick.foreign-invalid': (part: string) =>
				`${part}: beloppet i kontots valuta går inte att tolka.`,
			'quick.two-rests': () => 'Bara en rad kan ha = som belopp.',
			'quick.nothing-to-balance': () => 'Det finns inget för = att balansera.',
			'quick.template-unknown': (part: string) => `${part}: det finns ingen sådan konteringsmall.`,
			'quick.template-ambiguous': (part: string) =>
				`${part}: flera konteringsmallar börjar så. Skriv mer av namnet.`
		}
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
		previousField: 'Föregående fält',
		saveVoucher: 'Spara verifikationen',
		nextFieldEnter: 'Nästa fält i registreringen',
		rowUpDown: 'Samma kolumn i raden över eller under',
		fillRest: 'Fyll i det som återstår (i ett beloppsfält)',
		newLine: 'Ny rad',
		removeLine: 'Ta bort raden',
		openAccounts: 'Öppna kontolistan'
	},
	device: {
		title: 'Logga in ett program',
		lead: 'Skriv koden som programmet visar, till exempel efter kommandot gcse login.',
		code: 'Kod',
		codeHelp: 'Åtta bokstäver, till exempel BCDF-GHJK.',
		codeInvalid: 'En kod är åtta bokstäver. Kontrollera vad programmet visar.',
		look: 'Fortsätt',
		asks: (name: string) => `${name} vill logga in som du`,
		asksLead: (user: string) =>
			`Programmet får göra det som du (${user}) får göra genom API:t. Inloggningen gäller tills du avslutar den under Mitt konto, eller tills den har stått oanvänd i 30 dagar.`,
		program: 'Program',
		address: 'Frågar från',
		askedAt: 'Frågade',
		warning:
			'Säg ja bara om du själv har startat inloggningen och koden är den som ditt eget program visar. Har någon annan bett dig skriva in koden ska du säga nej.',
		approve: 'Ja, logga in programmet',
		deny: 'Nej',
		approved: 'Programmet är inloggat',
		approvedLead: 'Du kan stänga sidan. Inloggningen syns under Mitt konto och kan avslutas där.',
		denied: 'Programmet loggades inte in',
		another: 'Skriv en annan kod',
		toAccount: 'Till Mitt konto',
		viaDevice: 'Program som du har loggat in med kod',
		signIn: 'Logga in ett program med kod'
	},
	desk: {
		nav: 'Konto och administration',
		companies: 'Företag',
		account: 'Mitt konto',
		users: 'Användare',
		allCompanies: 'Alla företag',
		log: 'Logg',
		mail: 'E-post',
		email: 'E-postadress',
		emailColumn: 'E-post',
		emailHelp: 'Dit kan länken för lösenordet skickas.',
		sendLink: 'Skicka länken med e-post',
		sendLinkNeedsAddress: 'Ange en e-postadress för att skicka länken.',
		sendLinkNoAccount: 'Servern har inget e-postkonto. Det ställs in under E-post.',
		sendNewLink: 'Skicka ny länk med e-post',
		editUser: 'Ändra namn och e-post',
		linkSentTitle: (username: string) => `Länken till ${username} är skickad`,
		linkSentBody: (to: string) => `Länken gick med e-post till ${to}. Den visas inte här.`,
		linkNotSent: (to: string) =>
			`Länken gick inte att skicka till ${to}. Lämna den på annat sätt; den visas en gång.`,
		copy: 'Kopiera',
		copied: 'Kopierat.',
		never: 'Aldrig',
		actions: 'Åtgärder',
		loadFailed: 'Det gick inte att läsa in.',
		passwordTitle: 'Lösenord',
		passwordHelp:
			'När du byter lösenord loggas du ut i alla andra webbläsare. Dina API-nycklar påverkas inte: återkalla dem nedan om någon annan kan ha kommit åt kontot.',
		currentPassword: 'Nuvarande lösenord',
		changePassword: 'Byt lösenord',
		passwordChanged: 'Lösenordet är bytt.',
		sessionsTitle: 'Inloggade webbläsare',
		sessionsHelp:
			'Här syns var du är inloggad. Logga ut en webbläsare som du inte längre använder.',
		browser: 'Webbläsare',
		unknownBrowser: 'Okänd webbläsare',
		signedInAt: 'Inloggad',
		lastSeen: 'Senast använd',
		thisBrowser: 'Den här',
		signOutSession: 'Logga ut',
		signOutSessionOf: (browser: string) => `Logga ut ${browser}`,
		sessionEnded: 'Webbläsaren är utloggad.',
		keysTitle: 'API-nycklar',
		keysHelp:
			'En nyckel låter ett program, till exempel gcse, arbeta som du. Den kan begränsas till ett företag och till en roll.',
		newKey: 'Ny nyckel',
		newKeyBody:
			'Nyckeln visas en enda gång när den har skapats. Spara den där programmet ska använda den.',
		keyName: 'Namn',
		keyNameHelp: 'Till exempel vilket program som ska använda den.',
		keyCompany: 'Företag',
		keyAllCompanies: 'Alla mina företag',
		keyRole: 'Högsta roll',
		keyOwnRole: 'Samma som min',
		keyExpires: 'Gäller till och med',
		keyExpiresHelp: 'Lämna tomt för en nyckel utan slutdatum.',
		keyCreated: 'Skapad',
		keyLastUsed: 'Senast använd',
		keyState: 'Läge',
		keyGood: 'Giltig',
		keyRevoked: 'Återkallad',
		keyExpired: 'Utgången',
		revoke: 'Återkalla',
		revokeKey: (name: string) => `Återkalla ${name}`,
		keyRevokedNow: 'Nyckeln är återkallad.',
		noKeys: 'Du har inga nycklar.',
		keyMadeTitle: 'Nyckeln är skapad',
		keyMadeBody: 'Kopiera nyckeln nu. Den visas inte igen.',
		theKey: 'Nyckel',
		create: 'Skapa',
		done: 'Klar',
		usersTitle: 'Användare',
		usersHelp:
			'En användare tas aldrig bort och ett användarnamn återanvänds aldrig, eftersom namnet är signaturen i bokföringen. Den som inte ska ha åtkomst stängs av.',
		addUser: 'Ny användare',
		addUserBody:
			'Användaren väljer själv sitt lösenord med en länk som du får när kontot är skapat och lämnar över.',
		username: 'Användarnamn',
		usernameHelp: '3–64 tecken: a–z, 0–9, punkt, understreck, @ och bindestreck. Kan inte ändras.',
		displayName: 'Namn',
		organisationAdministrator: 'Administratör för organisationen',
		administratorBadge: 'Administratör',
		state: 'Läge',
		states: { invited: 'Har inte valt lösenord', active: 'Aktiv', disabled: 'Avstängd' },
		lastLogin: 'Senast inloggad',
		actionsFor: (username: string) => `Åtgärder för ${username}`,
		newLink: 'Ny länk för lösenord',
		disable: 'Stäng av',
		enable: 'Släpp in igen',
		makeAdministrator: 'Gör till administratör',
		removeAdministrator: 'Ta bort administratörsrollen',
		userChanged: 'Användaren är ändrad.',
		linkTitle: (username: string) => `Länk för ${username}`,
		linkBody:
			'Lämna över länken så att bara användaren ser den. Den som har länken kan välja lösenordet. Länken gäller en gång.',
		linkExpires: (time: string) => `Gäller till ${time}.`,
		theLink: 'Länk',
		companiesTitle: 'Alla företag',
		companiesHelp:
			'Du ser alla företag i organisationen och sköter deras medlemmar. Bokföringen i ett företag öppnar du bara om du har en roll där.',
		addCompany: 'Nytt företag',
		addCompanyBody: 'Du blir företagets administratör. Kontoplanen läses in från mallen du väljer.',
		companyName: 'Företagets namn',
		chart: 'Kontoplan',
		noChart: 'Ingen (lägg upp konton själv)',
		bookLanguage: 'Bokföringens språk',
		bookLanguageHelp: 'Kontonamn och rapporter skrivs på det språket. Kan inte ändras senare.',
		companyMade: (name: string) => `${name} är skapat.`,
		myRole: 'Min roll',
		noRole: 'Ingen',
		open: 'Öppna',
		openCompany: (name: string) => `Öppna ${name}`,
		members: 'Medlemmar',
		removeTitle: 'Ta bort företaget',
		removeHelp:
			'Företaget försvinner för alla medlemmar. Bokföringen och underlagen raderas inte: de flyttas till serverns papperskorg, där den som sköter servern hittar dem. Riktig bokföring ska enligt lag finnas kvar i sju år efter räkenskapsåret.',
		remove: 'Ta bort företaget …',
		removeDialogTitle: (name: string) => `Ta bort ${name}?`,
		removeDialogBody:
			'Ingen kommer åt företaget längre, och dess egna API-nycklar slutar gälla. Det kan inte ångras här i webbklienten.',
		removeName: 'Skriv företagets namn för att bekräfta',
		removeConfirm: 'Ta bort',
		removed: (name: string) => `${name} är borttaget.`,
		membersOf: (name: string) => `Medlemmar i ${name}`,
		membersTitle: 'Medlemmar',
		membersHelp:
			'Den som har en roll i företaget når dess bokföring. Rollen avgör vad användaren får göra.',
		addMember: 'Lägg till medlem',
		memberUsernameHelp: 'Skriv användarnamnet exakt.',
		role: 'Roll',
		roleOf: (username: string) => `Roll för ${username}`,
		removeMember: (username: string) => `Ta bort ${username}`,
		memberSet: 'Rollen är sparad.',
		memberRemoved: 'Medlemmen är borttagen.',
		memberSince: 'Medlem sedan',
		logTitle: 'Logg',
		logHelp:
			'Inloggningar och ändringar av användare, länkar, nycklar, medlemmar och företag. Det som görs i ett företags bokföring står i företagets behandlingshistorik.',
		companyLogTitle: 'Senaste ändringar',
		logCompany: 'Företag',
		logAll: 'Alla',
		when: 'Tid',
		who: 'Vem',
		what: 'Händelse',
		about: 'Gäller',
		more: 'Visa fler',
		noEntries: 'Inget är loggat.',
		unknownUser: '(okänt användarnamn)',
		logActions: {
			'login.succeeded': 'Loggade in',
			'login.failed': 'Misslyckad inloggning',
			logout: 'Loggade ut',
			'session.ended': 'Loggade ut en webbläsare',
			'password.changed': 'Bytte lösenord',
			'password.chosen': 'Valde lösenord med länk',
			'user.created': 'Lade till användare',
			'user.changed': 'Ändrade användare',
			'link.created': 'Skapade länk för lösenord',
			'key.created': 'Skapade API-nyckel',
			'key.revoked': 'Återkallade API-nyckel',
			'member.set': 'Gav roll i företag',
			'member.removed': 'Tog bort roll i företag',
			'company.created': 'Skapade företag',
			'company.removed': 'Tog bort företag',
			'company.backed-up': 'Säkerhetskopierade företag',
			'gateway.initialised': 'Satte upp servern',
			'gateway.database-moved': 'Flyttade serverns egen databas',
			'gateway.backed-up': 'Säkerhetskopierade hela servern',
			'gateway.restored': 'Läste in en säkerhetskopia av hela servern',
			'mail.account-set': 'Ställde in e-postkonto',
			'mail.account-removed': 'Tog bort e-postkonto',
			'two-factor.enabled': 'Slog på tvåstegsverifiering',
			'two-factor.disabled': 'Stängde av tvåstegsverifiering',
			'two-factor.reset': 'Återställde tvåstegsverifiering',
			'two-factor.recovery-codes': 'Gjorde nya reservkoder',
			'two-factor.recovery-used': 'Loggade in med reservkod',
			'sign-in.settings-changed': 'Ändrade inloggningsinställningar',
			'sign-in-service.added': 'Lade till inloggningstjänst',
			'sign-in-service.changed': 'Ändrade inloggningstjänst',
			'sign-in-service.removed': 'Tog bort inloggningstjänst',
			'sign-in.linked': 'Kopplades till inloggningstjänst',
			'sign-in.unlinked': 'Tog bort koppling till inloggningstjänst',
			'sign-in.user-created': 'Fick användare genom inloggningstjänst',
			'sign-in.failed': 'Misslyckad inloggning genom inloggningstjänst',
			'guest.asked': 'Bjöd in gäst',
			'guest.accepted': 'Tackade ja till inbjudan',
			'guest.declined': 'Tackade nej till inbjudan',
			'guest.left': 'Lämnade organisationen',
			'guest.removed': 'Tog bort gäst',
			'guest.withdrawn': 'Drog tillbaka inbjudan',
			'organisation.created': 'Lade upp organisation',
			'organisation.changed': 'Ändrade organisation',
			'registration.asked': 'Registrerade sig',
			'registration.confirmed': 'Bekräftade e-postadress vid registrering',
			'registration.approved': 'Godkände registrering',
			'registration.refused': 'Avslog registrering',
			'owner.set': 'Gjorde till den som sköter servern',
			'owner.unset': 'Sköter inte längre servern'
		} as Record<string, string>
	},
	organisations: {
		signInAt: (name: string) => `Du loggar in hos ${name}.`,
		pageUnknown: 'Det finns ingen organisation med den adressen. Du kan logga in ändå.',
		notMemberTitle: 'Du är inte med i den organisationen',
		notMemberBody:
			'Adressen hör till en organisation som du inte är medlem i, eller som inte finns.',
		toStart: 'Till startsidan',
		choose: 'Organisation',
		invited: (name: string) => `${name} har bjudit in dig.`,
		invitedMany: (count: number) => `${count} organisationer har bjudit in dig.`,
		answer: 'Svara under Mitt konto',
		shutBanner: (name: string) =>
			`${name} är avstängd av den som sköter servern. Ingenting i organisationen går att nå.`,
		title: 'Organisationer',
		help: 'Ditt konto hör till en organisation, ditt hem. Andra organisationer på servern kan bjuda in dig som gäst. Du når ingenting i en organisation förrän du har tackat ja.',
		name: 'Organisation',
		status: 'Du är',
		home: 'Hem',
		guest: 'Gäst',
		administrator: 'Administratör',
		pending: 'Inbjuden',
		suspended: 'Avstängd',
		current: 'Vald',
		askedBy: (who: string) => `Inbjuden av ${who}`,
		accept: 'Tacka ja',
		acceptOf: (name: string) => `Tacka ja till ${name}`,
		decline: 'Tacka nej',
		declineOf: (name: string) => `Tacka nej till ${name}`,
		leave: 'Lämna',
		leaveOf: (name: string) => `Lämna ${name}`,
		leaveTitle: (name: string) => `Lämna ${name}?`,
		leaveBody:
			'Du förlorar dina roller i organisationens företag, och dina API-nycklar för den slutar gälla. Ditt konto påverkas inte.',
		accepted: (name: string) => `Du är nu med i ${name}.`,
		declined: (name: string) => `Du har tackat nej till ${name}.`,
		left: (name: string) => `Du har lämnat ${name}.`,
		switchTo: 'Byt till',
		switchToOf: (name: string) => `Byt till ${name}`,
		guestBadge: 'Gäst',
		pendingBadge: 'Har inte svarat',
		inviteGuest: 'Bjud in gäst',
		inviteGuestBody:
			'En gäst har sitt konto i en annan organisation på servern och loggar in som vanligt. Gästen måste tacka ja innan den kan få roller i företagen.',
		guestUsernameHelp: 'Skriv användarnamnet exakt.',
		guestInvited: (username: string) => `${username} är inbjuden.`,
		removeGuest: 'Ta bort ur organisationen',
		withdrawInvitation: 'Dra tillbaka inbjudan',
		removeGuestTitle: (username: string) => `Ta bort ${username} ur organisationen?`,
		removeGuestBody:
			'Gästen förlorar sina roller i organisationens företag. Kontot finns kvar i gästens egen organisation.',
		removeGuestConfirm: 'Ta bort',
		guestRemoved: (username: string) => `${username} är inte längre med i organisationen.`,
		pageNav: 'Organisationen',
		pageTitle: 'Organisationen',
		pageHelp:
			'Namnet visas för alla som är med i organisationen. Kortnamnet står i adressen till inloggningssidan, där organisationens egna inloggningstjänster visas.',
		nameLabel: 'Namn',
		shortName: 'Kortnamn',
		shortNameHelp: 'Ändras av den som sköter servern.',
		signInAddress: 'Inloggningssida',
		renamed: 'Namnet är ändrat.',
		companiesCount: 'Företag',
		usersCount: 'Användare',
		serverNav: 'Servern',
		serverTitle: 'Organisationer på servern',
		serverHelp:
			'Du sköter servern: lägger upp organisationer, byter namn på dem och stänger av dem. Du ser ingenting i organisationerna: inga företag, användare eller loggar.',
		add: 'Ny organisation',
		addBody:
			'Organisationen får sin första administratör direkt. En ny användare får en länk för att välja lösenord. Den som redan har ett konto på servern bjuds in och blir administratör efter att ha tackat ja.',
		shortNameMade: 'Lämna tomt för att göra det av namnet. 2–40 tecken: a–z, 0–9 och bindestreck.',
		firstAdministrator: 'Första administratören',
		adminNewOnly: 'Namn och e-postadress anges bara för en ny användare.',
		madeInvitedTitle: (name: string) => `${name} är upplagd`,
		madeInvited: (username: string) =>
			`${username} har redan ett konto på servern och är inbjuden som administratör. Organisationen har ingen administratör förrän inbjudan är besvarad.`,
		state: 'Läge',
		active: 'Aktiv',
		created: 'Upplagd',
		edit: 'Ändra namn, kortnamn och gränser',
		editTitle: (name: string) => `Ändra ${name}`,
		shortNameWarning:
			'Ett nytt kortnamn ändrar adressen till inloggningssidan. Den gamla adressen slutar gälla.',
		suspend: 'Stäng av',
		reopen: 'Öppna igen',
		suspendTitle: (name: string) => `Stäng av ${name}?`,
		suspendBody:
			'Ingen kommer in i organisationen, och dess företag stoppas. Inget tas bort, och organisationen kan öppnas igen.',
		suspendedNow: (name: string) => `${name} är avstängd.`,
		reopened: (name: string) => `${name} är öppnad igen.`,
		changed: 'Organisationen är ändrad.',
		actionsFor: (name: string) => `Åtgärder för ${name}`,
		none: 'Servern har inga organisationer.',
		serverLogTitle: 'Serverns logg',
		serverLogHelp:
			'Det som hör till servern som helhet: organisationer som har lagts upp, ändrats och stängts av, och vem som sköter servern. Det som görs i en organisation står i den organisationens logg.',
		usageTitle: 'Förbrukning',
		usageHelp:
			'Vad organisationen har av det den får ha. Gränserna sätts av den som sköter servern. En gräns stoppar aldrig bokföringen: det som nekas är nya företag, nya användare, nya filer och e-post.',
		usageWhat: 'Vad',
		usageUsed: 'Använt',
		usageLimit: 'Gräns',
		usageUsers: 'Användare och inbjudna',
		usageStorage: 'Lagring',
		usageMail: 'E-post senaste timmen',
		usageFull: 'Fullt',
		usageNoLimit: 'Ingen gräns',
		usageMeasured: (time: string) => `Lagringen mättes ${time}.`,
		quotasTitle: 'Gränser',
		quotasHelp:
			'Lämna ett fält tomt för ingen gräns. En lägre gräns tar aldrig bort något som redan finns.',
		quotaStorage: 'Lagring (MB)',
		quotaMail: 'E-post per timme',
		companiesOf: (name: string) => `Företag i ${name}`
	},
	registration: {
		title: 'Registrera en organisation',
		sentTitle: 'Bekräfta din e-postadress',
		waitingTitle: 'Väntar på godkännande',
		linkInvalidTitle: 'Länken gäller inte',
		introApproval:
			'Du får en egen organisation på servern och blir dess administratör. Först bekräftar du din e-postadress, sedan godkänns registreringen av den som sköter servern.',
		introOpen:
			'Du får en egen organisation på servern och blir dess administratör, så snart du har bekräftat din e-postadress.',
		sent: (email: string) =>
			`Ett brev är skickat till ${email}. Öppna länken i brevet för att bekräfta adressen.`,
		sentUntil: (time: string) => `Länken gäller till ${time}.`,
		waiting: 'E-postadressen är bekräftad. Du får ett brev när den som sköter servern har svarat.',
		toSignIn: 'Till inloggningen',
		linkInvalid: 'Länken är redan använd, för gammal eller felaktig.',
		again: 'Börja om',
		closed: 'Servern tar inte emot registreringar.',
		organisation: 'Organisationens namn',
		organisationHelp: 'Till exempel företagets eller byråns namn. Kan ändras senare.',
		name: 'Ditt namn',
		username: 'Användarnamn',
		email: 'E-postadress',
		emailHelp: 'Hit skickas länken som bekräftar adressen.',
		submit: 'Registrera',
		noAccount: 'Inget konto?',
		link: 'Registrera en organisation',
		listTitle: 'Registreringar',
		listHelpApproval:
			'De som har bekräftat sin e-postadress väntar på ditt svar. Ett godkännande lägger upp organisationen med serverns förvalda gränser och skickar en länk för att välja lösenord.',
		listHelpOpen:
			'Registreringen är öppen: den som bekräftar sin e-postadress får sin organisation direkt. Här står de som har registrerat sig.',
		listHelpClosed:
			'Registreringen är stängd. Här står de som registrerade sig medan den var öppen.',
		listNone: 'Ingen har registrerat sig.',
		asked: 'Bekräftad',
		approve: 'Godkänn',
		refuse: 'Avslå',
		approveOne: (name: string) => `Godkänn ${name}`,
		refuseOne: (name: string) => `Avslå ${name}`,
		approved: 'Godkänd',
		refused: 'Avslagen',
		approveTitle: (name: string) => `Godkänn ${name}?`,
		refuseTitle: (name: string) => `Avslå ${name}?`,
		approveBody: (username: string) =>
			`Organisationen läggs upp, och ${username} blir dess administratör och får en länk för att välja lösenord.`,
		refuseBody: (email: string) =>
			`Ingenting läggs upp. Ett brev om avslaget skickas till ${email}.`,
		approvedTitle: (name: string) => `${name} är upplagd`,
		refusedTitle: (name: string) => `${name} är avslagen`,
		told: (email: string) => `Ett brev är skickat till ${email}.`,
		notTold:
			'Brevet kunde inte skickas. Lämna beskedet på annat sätt; vid ett godkännande står länken för att välja lösenord här.'
	},
	local: {
		title: 'Företag',
		intro:
			'Varje företag öppnas i ett eget fönster eller en egen flik. Den här sidan är vägen till de andra företagen.',
		none: 'Här finns inga företag ännu. Lägg upp ett nytt, flytta hit ett från ett annat program med en SIE-fil, eller läs in en säkerhetskopia.',
		list: 'Företagen på den här datorn',
		open: 'Öppna',
		openCompany: (name: string) => `Öppna ${name} i ett eget fönster`,
		opensApart: 'öppnas i ett eget fönster',
		add: 'Nytt företag',
		addBody:
			'Företaget sparas på den här datorn. Kontoplanen läses in från mallen du väljer, eller följer med bokföringen från ett annat program.',
		startWith: 'Börja med',
		fromSie: 'Bokföring från ett annat program (SIE-fil)',
		fromSieHelp:
			'Företaget läggs upp tomt. SIE-filen väljer du i nästa steg, i företagets fönster.',
		made: (name: string) => `${name} är upplagt.`,
		madeOpen: 'Öppna företaget',
		madeSie: 'Öppna företaget och läs in SIE-filen',
		more: (name: string) => `Mer för ${name}`,
		backUp: 'Säkerhetskopiera',
		backingUp: 'Säkerhetskopierar …',
		backedUp: (file: string) => `Säkerhetskopian ${file} är sparad.`,
		backups: 'Säkerhetskopior',
		backupsHelp:
			'En säkerhetskopia är en enda fil med företagets bokföring och alla underlag. Kopiera filerna från mappen nedan till en annan disk eller en annan dator. En fil som ska läsas in läggs i samma mapp.',
		backupDirectory: 'Mappen för säkerhetskopior',
		noBackups: 'Det finns inga säkerhetskopior i mappen.',
		backupFile: 'Fil',
		backupCompany: 'Företag',
		backupMade: 'Sparad',
		backupSize: 'Storlek',
		backupDocuments: 'Underlag',
		refresh: 'Läs mappen igen',
		restore: 'Läs in',
		restoreOf: (file: string) => `Läs in ${file}`,
		restoring: 'Läser in …',
		restored: (name: string) => `${name} är inläst från säkerhetskopian.`,
		restoredIncomplete: (missing: number, changed: number) =>
			`Alla underlag kom inte med som de var: ${missing} saknas och ${changed} har ändrats. Kontrollera företagets underlag.`,
		restoreExists:
			'Företaget finns redan på den här datorn. Ta bort det först om det är säkerhetskopian som ska gälla.',
		remove: 'Ta bort …',
		removeBody:
			'Företaget försvinner från listan. Bokföringen och underlagen raderas inte: de flyttas till mappen för borttagna företag. Ta gärna en säkerhetskopia först. Riktig bokföring ska enligt lag finnas kvar i sju år efter räkenskapsåret.',
		where: 'Var filerna ligger',
		whereHelp: 'Allt som programmet sparar ligger på den här datorn, i de här mapparna.',
		whereCompanies: 'Företagen, en mapp för varje',
		whereBackups: 'Säkerhetskopior',
		whereTrash: 'Borttagna företag',
		copy: 'Kopiera sökvägen',
		copied: 'Sökvägen är kopierad.',
		quit: 'Avsluta GnuCash SE',
		quitBody:
			'Programmet avslutas, och fönstren med företag slutar fungera. Det som är sparat finns kvar.',
		quitHelp: (minutes: number) =>
			`Programmet avslutas också av sig självt ${minutes} minuter efter att det sista fönstret har stängts.`,
		quitConfirm: 'Avsluta',
		endedTitle: 'GnuCash SE har avslutats',
		ended: 'Du kan stänga fönstret. Starta programmet från programmenyn när du vill fortsätta.',
		goneTitle: 'Programmet svarar inte',
		gone: 'GnuCash SE har troligen avslutats. Starta programmet från programmenyn igen.',
		entryTitle: 'Öppna GnuCash SE igen',
		entry:
			'Det här fönstret är inte längre inne i programmet. Starta GnuCash SE från programmenyn, så öppnas ett nytt fönster.',
		allCompanies: 'Alla företag'
	},
	twoFactor: {
		title: 'Tvåstegsverifiering',
		on: 'På',
		off: 'Av',
		column: 'Tvåstegsverifiering',
		help: 'Med tvåstegsverifiering loggar du in med lösenordet och en kod från en autentiseringsapp i din telefon. Den som har kommit över lösenordet kommer då inte in.',
		onSince: (time: string) => `På sedan ${time}.`,
		codesLeft: (count: number) =>
			count === 1 ? 'En reservkod är kvar.' : `${count} reservkoder är kvar.`,
		fewCodesLeft:
			'Reservkoderna är nästan slut. Gör nya, så att du kommer in om telefonen försvinner.',
		requiredHere: 'Organisationen kräver tvåstegsverifiering av alla som loggar in med lösenord.',
		turnOnStart: 'Slå på tvåstegsverifiering',
		setupIntro:
			'Du behöver en autentiseringsapp i telefonen, till exempel Aegis, FreeOTP eller den som finns i din lösenordshanterare. Börja med att skriva lösenordet igen.',
		passwordAgain: 'Lösenord',
		continue: 'Fortsätt',
		scan: 'Läs av QR-koden med autentiseringsappen. Går det inte att läsa av den skriver du in nyckeln i appen i stället.',
		qrAlt: 'QR-kod med nyckeln till autentiseringsappen',
		secret: 'Nyckel',
		firstCode: 'Skriv koden som appen visar nu',
		turnOn: 'Slå på',
		isOn: 'Tvåstegsverifiering är på.',
		othersSignedOut: 'Andra webbläsare där du var inloggad har loggats ut.',
		codesHeading: 'Reservkoder för GnuCash SE',
		codesTitle: 'Reservkoder',
		codesHelp:
			'Varje reservkod loggar in en gång i stället för en kod från appen, om telefonen är borta. Spara dem på ett säkert ställe, till exempel i lösenordshanteraren eller på papper. De visas inte igen.',
		copyCodes: 'Kopiera koderna',
		codesSaved: 'Jag har sparat koderna',
		newCodes: 'Nya reservkoder …',
		newCodesBody: 'De gamla reservkoderna slutar gälla när de nya har gjorts.',
		makeCodes: 'Gör nya koder',
		newCodesDone: 'Nya reservkoder',
		newCodesDoneBody: 'De gamla gäller inte längre.',
		turnOff: 'Stäng av',
		turnOffTitle: 'Stäng av tvåstegsverifiering',
		turnOffBody:
			'Därefter räcker lösenordet för att logga in. Nyckeln i appen och reservkoderna slutar gälla.',
		turnedOff: 'Tvåstegsverifiering är avstängd.',
		code: 'Kod',
		codeHelp: 'Sex siffror från autentiseringsappen, eller en reservkod.',
		signInTitle: 'Tvåstegsverifiering',
		signInAs: (username: string) => `Loggar in som ${username}.`,
		back: 'Tillbaka',
		lost: 'Saknar du både telefonen och reservkoderna? Be en administratör återställa tvåstegsverifieringen.',
		enrolTitle: 'Slå på tvåstegsverifiering',
		enrol:
			'Organisationen kräver tvåstegsverifiering. Slå på den för att komma vidare. Det görs en gång.',
		settingsTitle: 'Inloggning',
		settingsHelp:
			'Hur organisationens användare loggar in. Var och en slår själv på tvåstegsverifiering under Mitt konto.',
		require: 'Kräv tvåstegsverifiering av alla',
		requireHelp:
			'Den som loggar in med lösenord och inte har slagit på tvåstegsverifiering får göra det innan något annat går att nå. Det gäller också dem som redan är inloggade. API-nycklar berörs inte.',
		usersWithFactor: (count: number, total: number) =>
			`${count} av ${total} aktiva användare har slagit på tvåstegsverifiering.`,
		settingsSaved: 'Inställningen är sparad.',
		reset: 'Återställ tvåstegsverifiering …',
		resetTitle: (username: string) => `Återställ tvåstegsverifiering för ${username}?`,
		resetBody:
			'För den som har blivit av med både telefonen och reservkoderna. Användaren loggar sedan in med bara lösenordet och loggas ut överallt. Försäkra dig om att det verkligen är användaren som ber om det.',
		resetConfirm: 'Återställ',
		resetDone: (username: string) => `Tvåstegsverifieringen för ${username} är återställd.`
	},
	signInServices: {
		title: 'Inloggningstjänster',
		help: 'Med en inloggningstjänst (OpenID Connect) loggar användarna in med kontot de redan har hos organisationen. Inloggningssidan får en knapp för varje tjänst som är på. Lösenordet här fungerar som förut.',
		none: 'Ingen inloggningstjänst är upplagd.',
		add: 'Lägg till tjänst',
		addTitle: 'Lägg till inloggningstjänst',
		editTitle: (name: string) => `Ändra ${name}`,
		name: 'Namn',
		nameHelp: 'Står på knappen på inloggningssidan.',
		id: 'Kortnamn',
		idHelp:
			'2–32 tecken: a–z, 0–9 och bindestreck. Står i adressen nedan och kan inte ändras sedan.',
		issuer: 'Utfärdare',
		issuerHelp:
			'Tjänstens adress, precis som tjänsten själv anger den (issuer). Börjar med https://.',
		issuerChangeHelp:
			'Byter du utfärdare tas användarnas kopplingar till tjänsten bort, de som har loggat in genom den loggas ut, och klienthemligheten måste anges igen.',
		clientId: 'Klient-id',
		clientSecret: 'Klienthemlighet',
		clientSecretHelp: 'Sparas förseglad på servern och visas aldrig igen.',
		clientSecretKeep: 'Lämna tomt för att behålla den som är sparad.',
		callback: 'Adress att registrera hos tjänsten',
		callbackHelp:
			'Lägg in adressen hos tjänsten som tillåten adress att skicka tillbaka till (redirect URI).',
		callbackNeedsId: 'Adressen visas när kortnamnet är ifyllt.',
		trustEmail: 'Koppla användare på bekräftad e-postadress',
		trustEmailHelp:
			'Första gången någon loggar in genom tjänsten kopplas de till den användare här som har samma e-postadress, om tjänsten säger att adressen är bekräftad. Slå bara på det för en tjänst som organisationen själv styr över: den som styr tjänsten avgör vem som blir vem.',
		createUsers: 'Skapa användare vid första inloggningen',
		createUsersHelp:
			'Den som tjänsten känner men som saknar användare här får en, utan roller i något företag. Annars måste användaren läggas upp här först.',
		enabled: 'På',
		enabledHelp:
			'En tjänst som stängs av försvinner från inloggningssidan, och de som har loggat in genom den loggas ut.',
		on: 'På',
		off: 'Av',
		state: 'Läge',
		linked: 'Kopplade användare',
		trustsEmail: 'Kopplar på e-postadress',
		createsUsers: 'Skapar användare',
		edit: 'Ändra …',
		remove: 'Ta bort …',
		actionsFor: (name: string) => `Åtgärder för ${name}`,
		added: (name: string) => `${name} är tillagd.`,
		saved: (name: string) => `${name} är sparad.`,
		removeTitle: (name: string) => `Ta bort ${name}?`,
		removeBody: (users: number) =>
			users === 0
				? 'Knappen försvinner från inloggningssidan.'
				: users === 1
					? 'Knappen försvinner från inloggningssidan. En användare är kopplad till tjänsten: kopplingen tas bort, och har användaren loggat in genom tjänsten loggas den ut. Användaren finns kvar och loggar sedan in med lösenord.'
					: `Knappen försvinner från inloggningssidan. ${users} användare är kopplade till tjänsten: kopplingarna tas bort, och de som har loggat in genom tjänsten loggas ut. Användarna finns kvar och loggar sedan in med lösenord.`,
		removeConfirm: 'Ta bort',
		removed: (name: string) => `${name} är borttagen.`,
		column: 'Inloggningstjänst',
		unlink: (service: string) => `Ta bort kopplingen till ${service} …`,
		unlinkTitle: (username: string, service: string) =>
			`Ta bort kopplingen mellan ${username} och ${service}?`,
		unlinkBody:
			'Användaren loggas ut där den har loggat in genom tjänsten. Nästa inloggning genom tjänsten kopplas på nytt bara om tjänstens inställningar tillåter det.',
		unlinkConfirm: 'Ta bort kopplingen',
		unlinked: (username: string, service: string) =>
			`${username} är inte längre kopplad till ${service}.`,
		viaService: 'Genom inloggningstjänst',
		viaProxy: 'Genom serverns inloggning'
	},
	parties: {
		customer: {
			title: 'Kunder',
			add: 'Ny kund',
			empty: 'Här finns inga kunder ännu.',
			formHelp: 'Uppgifterna skrivs på nya fakturor. En utställd faktura ändras inte.',
			vat: 'Försäljningen beskattas som',
			paymentDaysHelp: 'Lämna tomt för villkoret i fakturainställningarna.',
			language: 'Fakturans språk',
			account: 'Konto för kundfordringar',
			removeBody: 'Kunden tas bort ur registret. Den har inga fakturor.'
		},
		supplier: {
			title: 'Leverantörer',
			add: 'Ny leverantör',
			empty: 'Här finns inga leverantörer ännu.',
			formHelp: 'Uppgifterna föreslås när en faktura från leverantören registreras.',
			vat: 'Inköpen beskattas som',
			paymentDaysHelp: 'Lämna tomt för villkoret i fakturainställningarna.',
			language: 'Språk',
			account: 'Konto för leverantörsskulder',
			removeBody: 'Leverantören tas bort ur registret. Den har inga fakturor.'
		},
		search: 'Sök',
		searchPlaceholder: 'Namn, nummer eller ort',
		showHidden: 'Visa dolda',
		shown: (count: number) => (count === 1 ? '1 visas' : `${count} visas`),
		fetchMore: 'Visa fler',
		noMatch: 'Inget stämmer med urvalet.',
		name: 'Namn',
		number: 'Nummer',
		numberNext: 'Nästa',
		person: 'Privatperson',
		privatePerson: 'Privatperson',
		organisationNumber: 'Organisationsnummer',
		personalNumber: 'Personnummer',
		vatNumber: 'VAT-nummer',
		address: 'Adress',
		street: 'Gatuadress eller box',
		postalCode: 'Postnummer',
		city: 'Ort',
		country: 'Land',
		countryHelp: 'Två bokstäver. Tomt är Sverige.',
		contact: 'Kontaktperson',
		contactHelp: 'Föreslås som Er referens.',
		email: 'E-post',
		phone: 'Telefon',
		vatWays: {
			domestic: 'Sverige, med moms',
			construction: 'Sverige, omvänd moms inom bygg',
			eu: 'Företag i annat EU-land',
			export: 'Land utanför EU',
			import: 'Land utanför EU'
		},
		paymentDays: 'Betalningsvillkor, dagar',
		payTo: 'Betalas till',
		more: 'Språk, valuta, konto och anteckning',
		asSettings: 'Som i inställningarna',
		languages: { sv: 'Svenska', en: 'Engelska' },
		currency: 'Valuta',
		accountHelp: 'Lämna tomt för det vanliga kontot.',
		note: 'Anteckning',
		noteHelp: 'Bara för er. Den skrivs aldrig på en faktura.',
		hidden: 'Dold: föreslås inte på nya fakturor',
		editTitle: (name: string) => `Ändra ${name}`,
		saved: (name: string) => `${name} är sparad`,
		added: (name: string) => `${name} är upplagd`,
		removed: (name: string) => `${name} är borttagen`,
		remove: (name: string) => `Ta bort ${name}`,
		removeTitle: (name: string) => `Ta bort ${name}?`,
		remarks: {
			'organisation-number.check-digit':
				'Kontrollsiffran i organisationsnumret eller personnumret stämmer inte.',
			'plusgiro.check-digit': 'Kontrollsiffran i plusgironumret stämmer inte.',
			'vat-number.missing': 'VAT-nummer saknas, och behövs för den här försäljningen.'
		}
	},
	articles: {
		title: 'Artiklar',
		add: 'Ny artikel',
		empty: 'Här finns inga artiklar ännu. De behövs inte för att fakturera, men sparar skrivande.',
		searchPlaceholder: 'Namn eller nummer',
		formHelp: 'En fakturarad fylls i med det som står här, och kan sedan ändras.',
		text: 'Mer text',
		textHelp: 'Skrivs under benämningen på fakturan.',
		kind: 'Slag',
		kinds: { service: 'Tjänst', goods: 'Vara' },
		price: 'Pris utan moms',
		unit: 'Enhet',
		unitExample: 'st, tim',
		vat: 'Moms',
		account: 'Försäljningskonto',
		accountHelp: 'Lämna tomt för kontot som hör till momsen.',
		removeBody: 'Artikeln tas bort ur registret. Fakturor som har den ändras inte.'
	},
	invoices: {
		title: 'Fakturor',
		newTitle: 'Ny faktura',
		draftTitle: 'Utkast till faktura',
		creditDraft: 'Utkast till kreditfaktura',
		creditOf: (number: string) => `Kreditera faktura ${number}`,
		invoiceNumber: (number: string) => `Faktura ${number}`,
		creditNumber: (number: string) => `Kreditfaktura ${number}`,
		creditShort: '(kredit)',
		customer: 'Kund',
		number: 'Fakturanummer',
		date: 'Fakturadatum',
		dateHelp: 'Tomt: dagen den ställs ut.',
		due: 'Förfallodag',
		dueHelp: 'Tomt: enligt villkoret.',
		byTerms: 'Enligt villkoret',
		total: 'Belopp',
		reference: 'OCR eller referens',
		voucher: 'Verifikation',
		lines: 'Fakturarader',
		article: 'Artikel',
		noArticle: 'Ingen artikel stämmer. Skriv texten på raden i stället.',
		quantity: 'Antal',
		unit: 'Enhet',
		price: 'À-pris',
		discount: 'Rabatt %',
		vat: 'Moms',
		sum: 'Summa',
		orAmount: 'Eller belopp',
		showAccounts: 'Visa konton',
		text: 'Text före raderna',
		textHelp: 'Skrivs på fakturan.',
		more: 'Referenser, leverans, språk och valuta',
		yourReference: 'Er referens',
		ourReference: 'Vår referens',
		order: 'Ert ordernummer eller märke',
		delivered: 'Leveransdag',
		deliveredHelp: 'Om den är en annan än fakturadatum.',
		deliveredFrom: 'Levererat från och med',
		language: 'Språk',
		asCustomer: 'Som kunden har',
		creditsText: 'Vilken faktura den krediterar',
		creditsInvoice: 'Krediterar',
		showInvoice: 'Visa fakturan',
		exemptNote: 'Skäl till att momsen inte tas ut',
		exemptNoteHelp: 'Bara om det är ett annat än det som skrivs av sig självt.',
		pricesWithVat: 'Priserna är med moms',
		rate: (currency: string, own: string) => `Kurs: 1 ${currency} i ${own}`,
		rateHelp: 'Kursen på fakturadagen. Den senast använda föreslås.',
		changeCustomer: 'Ändra kunden',
		net: 'Summa utan moms',
		vatOf: (title: string, net: string) => `Moms ${title} på ${net}`,
		rounding: 'Avrundning',
		toPay: 'Att betala',
		toCredit: 'Att kreditera',
		inOwnCurrency: (own: string) => `I ${own}`,
		vatInOwnCurrency: 'Varav moms',
		notANumber: 'Det här är inget tal.',
		problemsTitle: 'Fakturan kunde inte sparas eller ställas ut',
		before: 'Innan den kan ställas ut:',
		readAgain: 'Läs in på nytt',
		remarksTitle: 'Att kontrollera',
		remarks: {
			'invoice.vat-unusual': 'Momsen på en rad är ovanlig för den här kunden.',
			'invoice.country-unusual': 'Kundens land är ovanligt för den här momsen.',
			'invoice.no-payment-means':
				'Fakturan säger inte hur den ska betalas. Bankgiro, plusgiro eller IBAN läggs in i fakturainställningarna.',
			'invoice.customer-address-missing':
				'Kundens adress saknas. Det går för en förenklad faktura på högst 4 000 kr.',
			'invoice.entered-at-once':
				'Varor till ett annat EU-land redovisas efter fakturans datum, så fakturan bokförs direkt också med kontantmetoden.'
		},
		saveDraft: 'Spara utkast',
		savedDraft: 'Utkastet är sparat',
		removeDraft: 'Ta bort utkastet',
		removeDraftTitle: 'Ta bort utkastet?',
		removeDraftBody: 'Det har inget nummer och är inte bokfört. Det går inte att få tillbaka.',
		removedDraft: 'Utkastet är borttaget',
		preview: 'Förhandsgranska',
		issue: 'Ställ ut',
		issueTitle: 'Ställa ut fakturan?',
		issueBody:
			'Fakturan får ett nummer och bokförs. Därefter kan den inte ändras, bara krediteras.',
		issueCreditTitle: 'Ställa ut kreditfakturan?',
		issueCreditBody:
			'Kreditfakturan får ett nummer och bokförs, och räknas av från fakturan. Därefter kan den inte ändras.',
		issueCashBody:
			'Fakturan får ett nummer. Den bokförs när den betalas. Därefter kan den inte ändras, bara krediteras.',
		issueCreditCashBody:
			'Kreditfakturan får ett nummer och räknas av från fakturan. Därefter kan den inte ändras.',
		issued: (number: string, credit: boolean) =>
			`${credit ? 'Kreditfaktura' : 'Faktura'} ${number} är utställd och bokförd`,
		issuedCash: (number: string, credit: boolean) =>
			`${credit ? 'Kreditfaktura' : 'Faktura'} ${number} är utställd`,
		leaveTitle: 'Lämna utan att spara?',
		leaveBody: 'Det som har ändrats sedan utkastet sparades försvinner.',
		leave: 'Lämna',
		mayNotWrite: 'Det här är ett utkast. Din roll kan bara läsa utställda fakturor.',
		credit: 'Kreditera',
		creditMade: 'Utkastet till kreditfaktura är klart att ändra och ställa ut',
		pay: 'Registrera betalning',
		settleCredit: 'Kvitta eller betala tillbaka',
		writeOff: 'Skriv av som kundförlust',
		settledTitle: 'Betalningar och kvittningar',
		notSettled: 'Inget är betalt.',
		creditNotes: 'Kreditfakturor',
		issuedBy: 'Utställd',
		removedExisting: 'Fakturan är borttagen',
		states: {
			draft: 'Utkast',
			open: 'Obetald',
			partly: 'Delvis betald',
			overdue: 'Förfallen',
			settled: 'Reglerad',
			overpaid: 'Betald för mycket',
			'credit-open': 'Att kvitta'
		},
		list: {
			caption: 'Fakturor till kunder, utkasten först och sedan de senaste',
			searchPlaceholder: 'Nummer, kund eller OCR',
			show: 'Visa',
			selections: {
				all: 'Alla',
				draft: 'Utkast',
				open: 'Obetalda',
				overdue: 'Förfallna',
				issued: 'Utställda'
			},
			allCustomers: 'Alla kunder',
			state: 'Läge',
			sent: 'Skickad',
			notSent: 'Inte skickad',
			reminded: (date: string) => `Påmind ${date}`,
			open: 'Kvar att betala',
			empty: 'Här finns inga fakturor ännu.'
		},
		sending: {
			title: 'Skickat',
			notSent: 'Fakturan är inte skickad.',
			elsewhere: 'Fakturan skickades från ett annat program.',
			theInvoice: 'Fakturan',
			ways: { mail: 'E-post', post: 'Post', other: 'På annat sätt' },
			mark: 'Märk som skickad …',
			markInvoice: 'Märk fakturan som skickad',
			markTitle: 'Märk som skickad',
			markBody: 'För det som inte skickades med e-post härifrån, som märks av sig självt.',
			how: 'Hur skickades den?',
			markNow: 'Märk som skickad',
			marked: 'Märkt som skickad'
		},
		reminders: {
			many: 'Påminnelser',
			remind: 'Påminn …',
			title: (number: string) => `Påminnelse om faktura ${number}`,
			one: (ordinal: number, number: string) => `Påminnelse ${ordinal} om faktura ${number}`,
			short: (ordinal: number) => `Påminnelse ${ordinal}`,
			help: 'Kunden blir påmind om det som är kvar att betala. Inget bokförs förrän det betalas.',
			due: 'Betalas senast',
			payBy: (date: string) => `betalas senast ${date}`,
			fee: 'Påminnelseavgift',
			feeHelp: 'Tomt: ingen avgift.',
			withInterest: 'Begär dröjsmålsränta',
			withCompensation: 'Begär förseningsersättning enligt lag (till företag och myndigheter)',
			textHelp: 'Tomt: en stående text på fakturans språk.',
			comesTo: (ordinal: number) => `Påminnelse ${ordinal}`,
			open: 'Kvar att betala av fakturan',
			period: (from: string, to: string, rate: string, amount: string) =>
				`Ränta ${from} – ${to}, ${rate} på ${amount}`,
			interestPaid: 'Betald ränta',
			earlierFees: 'Avgifter för tidigare påminnelser',
			compensation: 'Förseningsersättning',
			earlierCompensation: 'Förseningsersättning från en tidigare påminnelse',
			feesPaid: 'Betalda påminnelseavgifter',
			make: 'Skapa',
			makeAndSend: 'Skapa och skicka …',
			made: 'Påminnelsen är skapad',
			removed: 'Påminnelsen är borttagen',
			removeBody: 'Den är inte skickad. Den går inte att få tillbaka, men du kan skapa en ny.',
			listHelp:
				'Fakturor som inte är betalda i tid. En påminnelse blir en PDF, som kan skickas med e-post.',
			caption: 'Förfallna fakturor, den äldsta först',
			none: 'Inga fakturor är förfallna.',
			daysLate: 'Dagar sen',
			last: 'Senast påmind',
			never: 'Aldrig',
			count: (count: number) => (count === 1 ? '1 gång' : `${count} gånger`),
			overview: 'Förfallna kundfakturor',
			remarks: {
				'reference-rate.unknown':
					'Riksbankens referensränta är inte känd för hela tiden, så den senaste används. Lägg in den nya i fakturainställningarna.',
				'reminder.fee-again':
					'Kunden är redan påmind. En avgift till får bara tas ut om det är skäligt att påminna igen.',
				'reminder.fee-not-agreed':
					'Fakturan säger inget om en påminnelseavgift. Den får bara tas ut om den var avtalad innan skulden uppkom.',
				'reminder.invoice-not-sent': 'Fakturan är inte märkt som skickad.'
			}
		},
		existing: {
			add: 'Lägg in en äldre faktura',
			title: 'Faktura från ett annat program',
			help: 'En obetald faktura som ställdes ut innan ni började här. Den finns i de ingående balanserna och bokförs inte igen, men betalningen kan registreras här.',
			left: 'Kvar att betala',
			leftHelp: 'Tomt: hela beloppet.',
			credit: 'Det är en kreditfaktura',
			value: (own: string) => `Vad som är kvar, i ${own}`,
			valueHelp: 'Som det står i bokföringen.',
			saved: (number: string) => `Faktura ${number} är inlagd`,
			badge: 'Från ett annat program',
			removeBody: 'Den tas bort härifrån. Bokföringen ändras inte.'
		}
	},
	supplierInvoices: {
		title: 'Leverantörsfakturor',
		one: 'Leverantörsfaktura',
		newTitle: 'Ny leverantörsfaktura',
		caption: 'Fakturor från leverantörer, de senaste först',
		empty: 'Här finns inga leverantörsfakturor ännu.',
		searchPlaceholder: 'Nummer, leverantör eller OCR',
		allSuppliers: 'Alla leverantörer',
		supplier: 'Leverantör',
		serialShort: 'Nr',
		serial: (serial: number) => `Löpnummer här: ${serial}`,
		changeSupplier: 'Ändra leverantören',
		noPayTo: 'Bankgiro, plusgiro eller IBAN saknas',
		payToChanged: 'Ändrat sedan fakturan registrerades. Jämför med fakturan.',
		total: (currency: string) => `Fakturans belopp, ${currency}`,
		totalHelp: 'Med moms, som det står på fakturan.',
		creditsNone: 'Ingen som finns här',
		lines: 'Kontering',
		net: 'Utan moms',
		vatAmount: 'Momsbelopp',
		linesHelp:
			'Lämna beloppet tomt på en rad, så får den det som är kvar. Momsen räknas fram; skriv den bara om fakturan säger något annat, eller om allt inte får dras av.',
		more: 'Bokföringsdag, valuta och anteckning',
		booked: 'Bokförs den',
		bookedHelp: 'Tomt: fakturadatum, eller första dagen som inte är bokförd.',
		enter: 'Registrera',
		entered: (serial: number) => `Leverantörsfaktura ${serial} är registrerad`,
		before: 'Innan den kan registreras:',
		problemsTitle: 'Fakturan kunde inte registreras',
		leaveBody: 'Fakturan är inte registrerad. Det som är skrivet försvinner.',
		correct: 'Ändra',
		correctTitle: (number: string) => `Ändra faktura ${number}`,
		saveCorrection: 'Spara ändringen',
		corrected: 'Fakturan är ändrad',
		enteredBy: 'Registrerad',
		withdrawn: 'Fakturan är borttagen',
		voided: 'Fakturan är tillbakatagen och verifikationen rättad',
		withdrawPreliminary:
			'Verifikationen är preliminär och tas också bort. Underlagen läggs tillbaka i inkorgen.',
		withdrawPosted: (voucher: string) =>
			`Verifikation ${voucher} är bokförd och rättas med en ny. Fakturan finns kvar som tillbakatagen.`,
		voidBadge: 'Tillbakatagen',
		voidNote: 'Fakturan är tillbakatagen och ska inte betalas.',
		existingHelp:
			'En obetald faktura som bokfördes innan ni började här. Den finns i de ingående balanserna och bokförs inte igen, men betalningen kan registreras här.',
		remarks: {
			'supplier-invoice.number-used':
				'En annan faktura från leverantören har samma nummer. Kontrollera att det inte är samma faktura.',
			'supplier-invoice.booked-later':
				'Fakturans dag är redan bokförd, så den hamnar på första dagen som inte är det.',
			'supplier-invoice.reference-check-digit': 'Kontrollsiffran i OCR-numret stämmer inte.',
			'supplier-invoice.no-payment-means':
				'Leverantören har inget bankgiro, plusgiro eller IBAN här.',
			'supplier-invoice.vat-unusual': 'Momsen på en rad är ovanlig för den här leverantören.',
			'supplier-invoice.no-vat-box':
				'Kontot på en rad med omvänd moms hör inte till rätt ruta i momsdeklarationen. Välj ett konto för sådana inköp, eller ange motkonton i fakturainställningarna.',
			'invoice.entered-at-once':
				'Varor från ett annat EU-land redovisas efter fakturans datum, så fakturan bokförs direkt också med kontantmetoden.'
		},
		toPay: 'Att betala',
		overview: 'Förfallna leverantörsfakturor',
		toPayHelp:
			'Betala på banken, och registrera sedan här vad som är betalt. Varje faktura får en egen verifikation.',
		nothingToPay: 'Det finns inget att betala.',
		chooseAll: 'Välj alla',
		paidOn: 'Betalda den',
		paidFrom: 'Från konto',
		picked: (count: number, amount: string) =>
			count === 1 ? `1 vald, ${amount}` : `${count} valda, ${amount}`,
		registerPaid: 'Registrera som betalda',
		paid: (count: number) =>
			count === 1 ? 'Betalningen är registrerad' : `${count} betalningar är registrerade`,
		otherwise: 'Annat …',
		otherwiseOne: (number: string) => `Annat … ${number}: delbetala, kvitta eller koppla`
	},

	payments: {
		title: 'Betalningar',
		empty: 'Inga betalningar är registrerade ännu. De registreras från fakturan.',
		type: 'Slag',
		types: {
			payment: 'Betalning',
			linked: 'Kopplad verifikation',
			offset: 'Kvittning',
			loss: 'Kundförlust',
			claim: 'Skatteverkets beslut',
			repaid: 'Återbetalt till Skatteverket',
			undone: 'Tillbakatagen'
		},
		party: 'Kund eller leverantör',
		ofAll: 'Alla',
		/** What is said in one way of a customer and in another of a supplier. */
		customer: {
			of: 'Från kunder',
			party: 'Kund',
			payment: 'Betalning',
			happened: 'Pengar har kommit in',
			amountForeignHelp: 'Vad som kom in på kontot.',
			nothingOpen: 'Kunden har inget obetalt.',
			chargeHelp: 'Vad banken drog från betalningen.',
			interestHelp: 'Vad kunden betalade i ränta.',
			feeHelp: 'Vad kunden betalade i påminnelseavgift eller förseningsersättning.'
		},
		supplier: {
			of: 'Till leverantörer',
			party: 'Leverantör',
			payment: 'Utbetalning',
			happened: 'Pengar har betalats ut',
			amountForeignHelp: 'Vad som drogs från kontot.',
			nothingOpen: 'Inget är obetalt till leverantören.',
			chargeHelp: 'Vad banken tog utöver betalningen.',
			interestHelp: 'Vad som betalades i ränta.',
			feeHelp: 'Vad som betalades för en påminnelse.'
		},
		what: 'Vad har hänt?',
		ways: {
			linked: 'Betalningen är redan bokförd',
			offset: 'Kvitta mot kreditfaktura',
			loss: 'Kunden betalar inte'
		},
		titles: {
			payment: 'Registrera betalning',
			linked: 'Koppla en verifikation',
			offset: 'Kvitta fakturor',
			loss: 'Skriv av som kundförlust'
		},
		help: {
			payment: 'Betalningen blir en verifikation.',
			linked: 'Verifikationen säger att fakturan är betald. Inget mer bokförs.',
			offset: 'Kreditfakturan räknas av från fakturan.',
			loss: 'Fordran bokförs som förlust, och momsen på den tas tillbaka.'
		},
		save: {
			payment: 'Registrera',
			linked: 'Koppla',
			offset: 'Kvitta',
			loss: 'Skriv av'
		},
		saved: {
			payment: 'Betalningen är registrerad',
			linked: 'Verifikationen är kopplad',
			offset: 'Fakturorna är kvittade',
			loss: 'Förlusten är bokförd'
		},
		voucher: 'Verifikation',
		voucherHelp: 'Sök på nummer, belopp eller text.',
		voucherMissing: 'Välj en verifikation.',
		amount: (currency: string) => `Belopp i ${currency}`,
		amountHelp: 'Tomt: allt som är kvar.',
		account: 'Konto',
		accountHelp: (number: string) => `Tomt: ${number}.`,
		invoices: 'Fakturor',
		choose: 'Välj',
		chooseOne: (number: string) => `Välj ${number}`,
		part: 'Betalas av den',
		allOfIt: 'Allt',
		more: 'Bankavgift, ränta och påminnelseavgift',
		charge: 'Bankavgift',
		interest: 'Ränta',
		fee: 'Påminnelseavgift eller förseningsersättning',
		claimed: (interest: string, fee: string, compensation: string) =>
			`Påminnelserna har också begärt ${[
				interest && `${interest} i ränta`,
				fee && `${fee} i avgift`,
				compensation && `${compensation} i förseningsersättning`
			]
				.filter(Boolean)
				.join(' och ')}.`,
		takeClaimed: 'Fyll i det',
		note: 'Anteckning',
		posted: 'Så bokförs det',
		notPosted: 'Inget bokförs.',
		remarks: {
			'payment.overpaid':
				'Kunden har betalat för mycket. Det som är för mycket blir kvar på fakturan och kan betalas tillbaka eller kvittas.',
			'payment.overpaid-supplier':
				'Mer är betalt än fakturan är på. Det som är för mycket blir kvar på fakturan och kan betalas tillbaka eller kvittas.',
			'payment.loss-without-vat':
				'Fakturan är från ett annat program, så momsen på den är inte känd. Hela beloppet bokförs som förlust.'
		},
		undo: 'Ta tillbaka',
		undoTitle: 'Ta tillbaka betalningen?',
		undoOne: (date: string, what: string) => `Ta tillbaka ${date} ${what}`,
		undoLinked: 'Kopplingen tas bort. Verifikationen är kvar som den är.',
		undoPreliminary: 'Verifikationen är preliminär och tas bort. Fakturan blir obetald igen.',
		undoAgency: 'Fakturorna blir som de var innan. Därefter kan det registreras på nytt.',
		undoPosted: (voucher: string) =>
			`Verifikation ${voucher} är bokförd och rättas med en ny. Fakturan blir obetald igen.`,
		reason: 'Orsak',
		undone: 'Betalningen är tillbakatagen',
		undoneBadge: 'Tillbakatagen'
	},
	houseWork: {
		title: 'ROT och RUT',
		/* On the invoice */
		deduction: 'ROT- eller RUT-avdrag',
		none: 'Inget avdrag',
		help: 'Kunden betalar resten. Avdraget begär företaget av Skatteverket när kunden har betalat.',
		property: 'Fastighetsbeteckning',
		propertyHelp: 'För ett hus, till exempel NYBY 1:1.',
		association: 'Föreningens organisationsnummer',
		associationHelp: 'För en bostadsrätt, i stället för fastighetsbeteckningen.',
		apartment: 'Lägenhetsnummer',
		buyers: 'Vem som får avdraget',
		onlyCustomer: 'Kunden får hela avdraget.',
		addBuyer: 'Lägg till en köpare',
		removeBuyer: (row: number) => `Ta bort köpare ${row}`,
		buyerName: (row: number) => `Köpare ${row}, namn`,
		buyerNumber: (row: number) => `Personnummer ${row}`,
		buyerAmount: (row: number) => `Avdrag ${row}, kr`,
		equalShare: 'Lika stor del',
		cost: 'Avser',
		costs: { labour: 'Arbete', material: 'Material', other: 'Övrigt' },
		work: 'Typ av arbete',
		hours: 'Timmar',
		hoursOf: (hours: string) => `${hours} timmar`,
		deductionOf: (percent: number, labour: string) =>
			`Skattereduktion, ${percent} % av arbete för ${labour}`,
		remarks: {
			'house-work.over-limit':
				'Någon av köparna får mer än årets tak på de fakturor som är utställda här. Vad köparen har fått genom andra företag vet programmet inte.',
			'house-work.credited-after-claim':
				'Avdraget är redan begärt av Skatteverket. Det som krediteras kan behöva betalas tillbaka dit.'
		},
		/* Afterwards */
		status: {
			deduction: 'Avdrag på fakturan',
			credited: 'Krediterat',
			claimed: 'Begärt',
			received: 'Utbetalt av Skatteverket',
			refused: 'Nekat, betalas av kunden',
			open: 'Kvar hos Skatteverket'
		},
		showClaims: 'Begär utbetalning',
		payBack: 'Registrera återbetalning till Skatteverket',
		refusedRemark:
			'Det som Skatteverket inte betalar blir kundens skuld, och fakturan blir öppen igen.',
		decision: {
			title: (name: string) => `Skatteverkets beslut om ${name}`,
			help: 'Skriv det som Skatteverket betalade ut för varje faktura.',
			before: 'Begärt',
			amount: 'Utbetalt',
			saved: 'Beslutet är registrerat'
		},
		repaid: {
			title: (number: string) => `Återbetalning för faktura ${number}`,
			help: 'Det som företaget har betalat tillbaka till Skatteverket, eller som har dragits från en annan utbetalning.',
			before: 'Utbetalt förut',
			amount: 'Betalat tillbaka',
			saved: 'Återbetalningen är registrerad'
		},
		/* The requests */
		pageHelp:
			'När kunden har betalat sin del kan avdraget begäras av Skatteverket. Skapa en begäran, hämta filen och lämna in den i Skatteverkets e-tjänst för rot och rut.',
		claimable: 'Att begära',
		nothingClaimable: 'Det finns inget att begära. Fakturor kommer hit när kunden har betalat.',
		paidIn: (kind: string, year: number) => `${kind}, betalt ${year}.`,
		noLater: (date: string) => `Skatteverket ska ha begäran senast ${date}.`,
		tooLate: (date: string) => `Sista dagen var ${date}.`,
		paidOn: 'Betald',
		othersWorked: 'Andra i arbetet',
		subcontractor: 'Underentreprenör',
		staffing: 'Inhyrd personal',
		buyerCount: (count: number) => `(${count} köpare)`,
		toAskFor: 'Att begära',
		claimName: 'Begärans namn',
		makeClaim: (amount: string) => `Skapa begäran på ${amount} kr`,
		made: (name: string) => `${name} är skapad. Hämta filen och lämna in den hos Skatteverket.`,
		claims: 'Begäranden',
		noClaims: 'Inget är begärt ännu.',
		paidYear: 'Betalår',
		buyersShort: 'Köpare',
		buyer: 'Köpare',
		place: 'Bostad',
		paidOfIt: 'Betalt av det',
		claimed: 'Begärt',
		received: 'Utbetalt',
		states: { made: 'Skapad', decided: 'Beslutad' },
		file: 'Hämta filen',
		enterDecision: 'Registrera beslut',
		undoDecision: 'Ta tillbaka beslutet',
		removed: 'Begäran är borttagen',
		removeBody: 'Gör det bara om filen inte är inlämnad. Fakturorna kan sedan begäras på nytt.',
		madeBy: (when: string, who: string) => `Skapad ${when}${who ? ` av ${who}` : ''}.`
	},
	openItems: {
		receivables: 'Kundreskontra',
		payables: 'Leverantörsreskontra',
		date: 'Per den',
		byAge: 'Efter ålder',
		ages: ['Ej förfallet', '1–30 dagar', '31–60', '61–90', 'Över 90'],
		sum: 'Summa',
		items: 'Öppna poster',
		overdue: 'Dagar sen',
		compared: 'Jämfört med bokföringen',
		openInvoices: 'Öppna fakturor',
		notInBooks: 'Därav inte bokfört, eftersom det inte är betalt',
		nothing: 'Inget var öppet den dagen.',
		differsTitle: (amount: string) => `Det skiljer ${amount} mot bokföringen`,
		differs:
			'Något är bokfört direkt på kontot utan att höra till en faktura, eller en äldre faktura är inte inlagd här.'
	},
	cashMethod: {
		whenPaid: 'Bokförs när den betalas',
		title: 'Årets obetalda fakturor',
		intro:
			'Med kontantmetoden bokförs en faktura när den betalas. Det som är obetalt på räkenskapsårets sista dag bokförs den dagen, med moms. Gör det innan årets resultat räknas fram.',
		year: 'Räkenskapsår',
		stillDue: (date: string) => `Det som var obetalt ${date} är inte bokfört`,
		dueBody:
			'När perioden är bokförd är det för sent: då kommer fakturorna in i bokföringen först när de betalas, under fel år.',
		dueLink: 'Bokför årets obetalda fakturor',
		customers: 'Kundfakturor',
		suppliers: 'Leverantörsfakturor',
		open: 'Öppet',
		value: 'Bokförs',
		nothing: (date: string) => `Allt som var obetalt ${date} är bokfört.`,
		notCash: 'Företaget har faktureringsmetoden det året.',
		notEnded: (date: string) =>
			`Året slutar ${date}. Det här är vad som är obetalt så här långt; det bokförs när året är slut.`,
		posted: (date: string) =>
			`${date} är bokförd, så inget mer kan bokföras den dagen. Fakturorna bokförs när de betalas.`,
		enter: 'Bokför de obetalda',
		enterHelp:
			'Det blir en verifikation för kundfakturorna och en för leverantörsfakturorna. De är preliminära tills perioden bokförs.',
		entered: 'De obetalda fakturorna är bokförda',
		made: 'Gjorda verifikationer',
		count: 'Antal fakturor',
		takeBack: 'Ta tillbaka',
		takeBackOne: (of: string, total: string) => `Ta tillbaka ${of}, ${total}`,
		takeBackTitle: 'Ta tillbaka verifikationen?',
		takeBackBody:
			'Verifikationen tas bort, och fakturorna är åter obokförda. De kan bokföras på nytt.',
		takenBack: 'Verifikationen är tillbakatagen'
	},
	euSales: {
		title: 'Försäljning till EU',
		intro:
			'Underlag till den periodiska sammanställningen: vad som har fakturerats till företag i andra EU-länder, per VAT-nummer. Kreditfakturor är avräknade. Filen till Skatteverket görs inte här.',
		goods: 'Varor',
		services: 'Tjänster',
		noNumber: 'Saknas',
		nothing: 'Inget har fakturerats till andra EU-länder under perioden.'
	},
	invoiceSettings: {
		link: 'Adress, bankgiro, logotyp, nummerformat och konton för fakturor',
		title: 'Fakturainställningar',
		intro:
			'Det som skrivs på fakturorna, och hur de bokförs. Företagets namn och organisationsnummer ändras under',
		saved: 'Fakturainställningarna är sparade',
		companyTitle: 'Företaget på fakturan',
		seat: 'Säte',
		seatHelp: 'Orten där styrelsen har sitt säte. Krävs för ett aktiebolag.',
		website: 'Webbplats',
		fTax: 'Skriv ”Godkänd för F-skatt” på fakturorna',
		paymentTitle: 'Betalning',
		roundTotal: 'Avrunda till hela kronor',
		text: 'Text längst ned på varje faktura',
		lateTitle: 'Dröjsmålsränta och påminnelser',
		lateHelp:
			'Det här skrivs på fakturorna och gäller dem som ställs ut från och med nu. En äldre faktura behåller det som står på den.',
		lateInterest: 'Dröjsmålsränta',
		lateWays: {
			law: 'Enligt lag: referensräntan plus 8 procentenheter',
			agreed: 'Avtalad räntesats',
			none: 'Ingen'
		},
		lateRate: 'Räntesats, % per år',
		reminderFee: (currency: string) => `Påminnelseavgift, ${currency}`,
		reminderFeeHelp:
			'Högst 60 kr. Den måste vara avtalad med kunden innan skulden uppkommer. Tomt: ingen avgift.',
		lateCompensation: 'Begär förseningsersättning i påminnelser till företag och myndigheter',
		lateCompensationHelp:
			'Lagen ger 450 kr per faktura när ett företag eller en myndighet betalar för sent. Det kräver inget avtal och skrivs på fakturorna. Någon påminnelseavgift tas inte ut vid sidan av ersättningen, och privatpersoner berörs inte.',
		reminderDays: 'Dagar att betala efter en påminnelse',
		rates: 'Riksbankens referensränta',
		ratesHelp: (known: string) =>
			`Den ändras den 1 januari och den 1 juli. Programmet känner till ${known}. Lägg till den som saknas.`,
		rateFrom: 'Från och med',
		rate: 'Procent',
		rateAdd: 'Lägg till referensränta',
		rateRemove: (from: string) => `Ta bort referensräntan ${from}`.trim(),
		methodTitle: 'Bokföringsmetod',
		methodHelp:
			'Med faktureringsmetoden bokförs en faktura när den ställs ut eller kommer. Med kontantmetoden bokförs den när den betalas, och det som är obetalt vid räkenskapsårets slut bokförs då. Kontantmetoden får användas av den som normalt omsätter högst 3 miljoner kronor om året.',
		methodChange:
			'Metoden byts när ett räkenskapsår börjar. Den som redan redovisar moms ansöker om bytet hos Skatteverket.',
		methodBefore: (from: string) => `Före ${from} gäller faktureringsmetoden.`,
		methodOnly: 'Faktureringsmetoden gäller.',
		methodFrom: 'Från räkenskapsåret som börjar',
		method: 'Metod',
		methods: { invoice: 'Faktureringsmetoden', cash: 'Kontantmetoden' },
		methodAdd: 'Byt metod',
		methodRemove: (from: string) => `Ta bort bytet ${from}`.trim(),
		numbersTitle: 'Nummer',
		numbersHelp:
			'Skriv hur numret ska se ut. Löpnumret måste vara med och börjar aldrig om. Dessa variabler finns; de efter löpnumret bara för fakturor.',
		variables: {
			nr: 'löpnummer; {nr:4} fyller ut till fyra siffror',
			år: 'år, {år2} de två sista siffrorna',
			månad: 'månad; också {dag}, {vecka} och {kvartal}',
			räkenskapsår: 'räkenskapsår',
			typ: 'F för faktura och K för kreditfaktura',
			kund: 'kundnummer'
		},
		format: 'Format',
		first: 'Första numret',
		example: (numbers: string) => `Blir ${numbers} …`,
		invoiceNumbers: 'Fakturor',
		customerNumbers: 'Kunder',
		supplierNumbers: 'Leverantörer',
		articleNumbers: 'Artiklar',
		accountsTitle: 'Verifikationsserier och konton',
		accountsHelp: 'Lämna ett konto tomt för det som står inom parentes.',
		invoiceSeries: 'Serie för fakturor',
		paymentSeries: 'Serie för betalningar',
		supplierInvoiceSeries: 'Serie för leverantörsfakturor',
		logo: 'Logotyp',
		logoAlt: 'Logotypen på fakturorna',
		logoHelp: 'PNG eller JPEG på högst 1 MB. Den sparas direkt.',
		logoRemove: 'Ta bort logotypen',
		logoSaved: 'Logotypen är sparad',
		logoRemoved: 'Logotypen är borttagen'
	},
	mail: {
		pdf: 'PDF',
		pdfMaking: 'Gör PDF …',
		pdfReady: 'PDF:en är klar.',
		pdfOpen: 'Öppna PDF:en',
		pdfBlocked: 'Webbläsaren öppnade inte PDF:en i en ny flik. Öppna den med länken.',
		pdfUnavailable: 'Servern kan inte göra PDF: programmet Typst saknas där.',
		send: 'Skicka …',
		sendTitle: 'Skicka med e-post',
		sendBody: (report: string) =>
			`${report} skickas som PDF från företagets e-postkonto. Det som skickas står under Skickat.`,
		to: 'Till',
		toHelp: 'En eller flera adresser, åtskilda med kommatecken.',
		subject: 'Ämne',
		text: 'Meddelande',
		attachment: 'Bilaga',
		sendNow: 'Skicka',
		sent: (to: string) => `Skickat till ${to}.`,
		defaultSubject: (report: string, period: string, company: string) =>
			`${report} ${period} – ${company}`,
		defaultText: (report: string, period: string) =>
			`Hej!\n\nHär kommer ${report.toLowerCase()} för ${period}.\n`,
		noAccount: 'Företaget har inget e-postkonto. Det ställs in under Inställningar.',
		toSettings: 'Till inställningarna',
		serverSaid: (reply: string) => `E-postservern svarade: ${reply}`,
		accountTitle: 'E-post',
		accountHelp:
			'Rapporter skickas från företagets eget e-postkonto. Lösenordet lagras krypterat och visas aldrig igen.',
		serverAccountTitle: 'Serverns e-postkonto',
		serverAccountHelp:
			'Serverns konto används bara för att skicka länkar till nya användare. Företagen skickar från sina egna konton.',
		noAccountYet: 'Inget e-postkonto är inställt.',
		setUp: 'Ställ in e-post',
		host: 'Server (SMTP)',
		hostHelp: 'Till exempel smtp.exempel.se.',
		port: 'Port',
		security: 'Kryptering',
		securities: {
			starttls: 'STARTTLS (oftast port 587)',
			tls: 'TLS från början (oftast port 465)'
		},
		username: 'Konto',
		usernameHelp: 'Lämnas tomt om servern inte kräver inloggning.',
		password: 'Lösenord',
		passwordKept:
			'Ett lösenord är sparat. Lämna fältet tomt för att behålla det, så länge servern och kontot är desamma.',
		removePassword: 'Ta bort det sparade lösenordet',
		fromName: 'Avsändarnamn',
		fromAddress: 'Avsändaradress',
		replyTo: 'Svarsadress',
		signature: 'Signatur',
		signatureHelp: 'Står sist i varje meddelande.',
		noLogin: 'Ingen inloggning',
		passwordSet: 'Sparat',
		passwordNotSet: 'Inget',
		updated: (when: string, who: string) => `Ändrat ${when} av ${who}.`,
		removeAccount: 'Ta bort kontot',
		removeTitle: 'Ta bort e-postkontot?',
		removeBody:
			'Inget kan skickas förrän ett nytt konto är inställt. Loggen över det som skickats finns kvar.',
		saved: 'E-postkontot är sparat.',
		removed: 'E-postkontot är borttaget.',
		testTitle: 'Prova kontot',
		testHelp: 'Ett kort meddelande skickas till adressen, och svaret från e-postservern visas.',
		testTo: 'Till',
		testNow: 'Skicka testmeddelande',
		testSent: (to: string) => `Testmeddelandet är skickat till ${to}.`,
		readOnly: 'Bara företagets administratör kan ändra e-postkontot.',
		sentTitle: 'Skickat',
		sentHelp:
			'Allt som har skickats från företagets e-postkonto: när, av vem, till vem och med vilka bilagor. Filerna sparas inte; en rapport kan tas fram igen ur bokföringen.',
		serverSentHelp: 'Det som har skickats från serverns e-postkonto.',
		nothingSent: 'Inget har skickats ännu.',
		at: 'Tid',
		sender: 'Av',
		recipients: 'Till',
		attachments: 'Bilagor',
		outcome: 'Utfall',
		kinds: { message: 'Meddelande', test: 'Test', invitation: 'Inbjudan' },
		delivered: 'Skickat',
		notDelivered: 'Inte skickat',
		checksum: (sha256: string) => `SHA-256 ${sha256}`,
		more: 'Visa fler'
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
		'request.other-user':
			'Programmet körs av en annan användare på den här datorn och släpper bara in den användaren.',
		'request.length-required': 'Filens storlek saknas i anropet.',
		'request.too-large': 'Det som skickades är för stort.',
		'request.media-type': 'Servern tar bara emot JSON.',
		'cursor.invalid': 'Listan har ändrats; börja om från början.',
		'auth.required': 'Du är inte inloggad.',
		'auth.forbidden': 'Din roll tillåter inte det här.',
		'auth.credentials-invalid': 'Användarnamnet eller lösenordet stämmer inte.',
		'auth.proxy-no-user':
			'Du är inloggad hos serverns inloggning, men har ingen användare här. Be en administratör lägga till dig.',
		'auth.proxy-disabled': 'Din användare är avstängd. Kontakta en administratör.',
		'auth.throttled': 'För många misslyckade försök. Vänta en stund och försök igen.',
		'device.unknown':
			'Inget program väntar med den koden. En kod gäller i tio minuter och kan bara användas en gång.',
		'device.denied': 'Programmet loggades inte in.',
		'device.too-many': 'För många program väntar på att bli inloggade. Försök igen om en stund.',
		'device.slow-down': 'Programmet frågar för ofta.',
		'device.name-invalid': 'Programmets namn får bara ha vanliga tecken, högst 64.',
		'auth.busy': 'Många loggar in just nu. Försök igen strax.',
		'auth.second-factor-required': 'En kod från autentiseringsappen behövs.',
		'auth.second-factor-invalid': 'Koden stämmer inte. Vänta på nästa kod i appen och försök igen.',
		'two-factor.already-on': 'Tvåstegsverifiering är redan på.',
		'two-factor.setup-expired':
			'Det tog för lång tid, eller så har en ny nyckel begärts. Börja om från början.',
		'two-factor.code-incorrect': 'Koden stämmer inte. Vänta på nästa kod i appen och försök igen.',
		'two-factor.not-on': 'Tvåstegsverifiering är inte på.',
		'two-factor.required': 'Organisationen kräver tvåstegsverifiering. Den går inte att stänga av.',
		'two-factor.enrolment-required': 'Slå på tvåstegsverifiering först. Organisationen kräver det.',
		'link.invalid': 'Länken gäller inte längre. Be en administratör om en ny.',
		'sign-in-service.not-found': 'Inloggningstjänsten finns inte.',
		'sign-in-service.exists': 'Det finns redan en inloggningstjänst med det kortnamnet.',
		'sign-in-service.limit': 'Det går inte att lägga till fler inloggningstjänster.',
		'sign-in-service.invalid': 'Uppgifterna om inloggningstjänsten godtogs inte.',
		'sign-in-service.secret-required': 'Med en annan utfärdare måste klienthemligheten anges igen.',
		'sign-in-service.unreachable':
			'Servern kunde inte läsa tjänstens beskrivning på utfärdarens adress. Kontrollera adressen.',
		'identity.not-found': 'Användaren är inte kopplad till den inloggningstjänsten.',
		'password.unacceptable': 'Lösenordet ska ha minst 12 tecken.',
		'password.incorrect': 'Det nuvarande lösenordet stämmer inte.',
		'session.not-found': 'Sessionen finns inte längre.',
		'idempotency.key-missing': 'Begäran saknar en nyckel som gör att den kan upprepas säkert.',
		'user.not-found': 'Användaren finns inte.',
		'user.exists': 'Användarnamnet är upptaget. Ett användarnamn återanvänds aldrig.',
		'user.name-invalid':
			'Ett användarnamn har 3–64 tecken: a–z, 0–9, punkt, understreck, @ och bindestreck.',
		'user.email-invalid': 'E-postadressen är inte en adress: namn@domän.',
		'user.disabled': 'Användaren är avstängd.',
		'user.last-administrator':
			'Den sista administratören kan inte stängas av eller fråntas rollen.',
		'member.not-found': 'Användaren har ingen roll i företaget.',
		'user.guest':
			'Användaren är gäst här. Kontot sköts av gästens egen organisation: namn, e-postadress, lösenord och avstängning ändras där.',
		'user.server-owner':
			'Användaren sköter servern. Det kontot ändras bara av användaren själv, eller på servern med gcse-gateway.',
		'user.home':
			'Användarens konto hör till den här organisationen. Ett konto tas aldrig bort, det stängs av.',
		'organisation.not-found': 'Organisationen finns inte.',
		'organisation.member': 'Du är redan med i organisationen.',
		'organisation.suspended':
			'Organisationen är avstängd av den som sköter servern. Ingenting i den går att nå.',
		'organisation.name-invalid': 'Organisationens namn ska vara 1–200 tecken.',
		'organisation.slug-invalid':
			'Kortnamnet ska vara 2–40 tecken: a–z, 0–9 och bindestreck, med bokstav eller siffra först och sist.',
		'organisation.slug-taken': 'Kortnamnet används av en annan organisation.',
		'quota.companies':
			'Organisationen har så många företag som den får ha. Den som sköter servern kan höja gränsen.',
		'quota.users':
			'Organisationen har så många användare och inbjudna som den får ha. Den som sköter servern kan höja gränsen.',
		'quota.storage': 'Organisationens lagring är full. Den som sköter servern kan höja gränsen.',
		'quota.mail':
			'Organisationen har skickat så mycket e-post som den får på en timme. Försök igen senare.',
		'quota.invalid': 'En gräns är ett heltal från 0, eller tomt för ingen gräns.',
		'registration.limit': 'För många registreringar just nu. Försök igen om en stund.',
		'registration.invalid': 'Länken är redan använd, för gammal eller felaktig.',
		'registration.not-found': 'Registreringen finns inte.',
		'registration.decided': 'Registreringen är redan besvarad.',
		'registration.mail-failed':
			'Brevet med länken kunde inte skickas. Försök igen senare, eller kontakta den som sköter servern.',
		'member.role-unknown': 'Rollen finns inte.',
		'key.not-found': 'Nyckeln finns inte.',
		'key.name-invalid': 'Nyckeln behöver ett namn på högst 100 tecken.',
		'key.expiry-invalid': 'Giltighetstiden ska vara en tidpunkt i framtiden.',
		'key.limit': 'Du har redan femtio nycklar. Återkalla en först.',
		'company.exists': 'Företaget finns redan i registret.',
		'company.storage-unknown': 'Det går inte att avgöra var företagets bokföring ligger.',
		'company.timezone-unknown': 'Tidszonen finns inte.',
		'storage.missing': 'Företagets bokföring går inte att läsa.',
		'storage.unreachable': 'Databasservern går inte att nå.',
		'session.ended': 'Sessionen är slut. Logga in igen.',
		'session.code-invalid': 'Koden gäller inte längre.',
		'session.csrf': 'Sidan behöver läsas in igen innan det går att ändra något.',
		'session.unavailable': 'Den här servern tar inte emot inloggningar från webbläsare.',
		'backup.invalid':
			'Filen är inte en hel säkerhetskopia: den är skadad, avkortad eller ändrad. Ingenting lästes in.',
		'backup.missing': 'Säkerhetskopian finns inte i mappen längre.',
		'backup.newer':
			'Säkerhetskopian är gjord med en nyare version av GnuCash SE. Uppdatera programmet och försök igen.',
		'backup.needs-postgres':
			'Bokföringen i säkerhetskopian låg på en databasserver, och den här servern har ingen att lägga den på.',
		'backup.tool-missing':
			'Databasserverns program för att göra och läsa in säkerhetskopior är inte installerade på servern.',
		'backup.directory': 'Mappen för säkerhetskopior går inte att skriva i.',
		'backup.failed': 'Säkerhetskopian kunde inte göras.',
		'not-found': 'Det finns ingenting på den adressen.',
		'method.not-allowed': 'Det går inte att göra så med den här adressen.',
		conflict: 'Någon annan har ändrat detta sedan du läste det. Det senaste visas nu.',
		'precondition.required': 'Ändringen måste utgå från en känd version.',
		'idempotency.key-reused': 'Samma nyckel användes för en annan begäran.',
		'mail.host-invalid': 'Servern anges som ett värdnamn eller en IPv4-adress.',
		'mail.port-invalid': 'Porten är ett tal från 1 till 65535.',
		'mail.security-invalid': 'Anslutningen krypteras med STARTTLS eller TLS från början.',
		'mail.username-invalid': 'Kontot är högst 256 tecken på en rad.',
		'mail.password-invalid': 'Lösenordet är högst 1 024 tecken på en rad.',
		'mail.password-required': 'Skriv lösenordet igen när servern eller kontot ändras.',
		'mail.name-invalid': 'Namnet är högst 200 tecken på en rad.',
		'mail.address-invalid':
			'Adressen går inte att skicka e-post till: namn@domän, utan namn framför.',
		'mail.signature-invalid': 'Signaturen är högst 2 000 tecken text.',
		'mail.recipients-missing': 'Vem ska meddelandet till?',
		'mail.too-many-recipients': 'Ett meddelande går till högst 20 mottagare.',
		'mail.subject-invalid': 'Ämnet är 1 till 200 tecken på en rad.',
		'mail.text-invalid': 'Texten är högst 100 000 tecken.',
		'mail.attachment-invalid': 'Bilagan är inte en rapport som PDF i samma företag.',
		'mail.too-large': 'Bilagorna är tillsammans större än 20 MB.',
		'mail.no-account': 'Det finns inget e-postkonto inställt.',
		'mail.limit':
			'Så många meddelanden som får skickas på en timme är skickade. Försök igen senare.',
		'mail.private-host':
			'E-postservern ligger på ett internt nät, vilket serverns inställningar inte tillåter.',
		'mail.unreachable': 'E-postservern gick inte att nå.',
		'mail.no-answer': 'E-postservern svarade inte i tid.',
		'mail.tls-failed':
			'Det gick inte att ansluta krypterat till e-postservern, eller så är dess certifikat inte betrott.',
		'mail.login-failed': 'E-postservern godtog inte kontot och lösenordet.',
		'mail.refused': 'E-postservern tog inte emot meddelandet.',
		'mail.failed': 'Meddelandet gick inte att lämna till e-postservern.',
		'mail.password-unreadable': 'E-postkontots lösenord går inte längre att läsa. Ange det igen.',
		'user.email-missing': 'Användaren har ingen e-postadress att skicka länken till.',
		'idempotency.in-progress': 'Samma begäran håller redan på att utföras.',
		'server.failed':
			'Något gick fel i servern, och den läser in bokföringen på nytt. Se efter om en stund vad som är gjort innan du försöker igen.',
		'reload-required': 'Servern måste läsa in bokföringen på nytt.',
		'server.busy': 'Servern har för mycket att göra just nu. Försök igen strax.',
		'server.unavailable': 'Servern kan inte svara just nu. Försök igen strax.',
		'upstream.failed': 'Företagets bokföring gick inte att nå. Försök igen strax.',
		'storage.failed': 'Det gick inte att spara. Försök igen.',
		'storage.locked': 'Bokföringen används av ett annat program.',
		'storage.exists': 'Det finns redan något lagrat där.',
		'storage.not-found': 'Bokföringen finns inte där den borde.',
		'process.busy': 'Servern arbetar redan med ett företag.',
		'process.language-unknown': 'Språket finns inte.',
		'process.locale-missing': 'Servern saknar språket.',
		'process.timezone-unknown': 'Tidszonen finns inte.',
		'company.loading': 'Företaget läses in.',
		'company.too-many-open':
			'Servern har så många företag öppna som den får ha samtidigt, och alla används. Det här öppnas när ett annat har stängts.',
		'company.unavailable':
			'Företagets bokföring går inte att öppna just nu. Den som sköter servern behöver titta på den.',
		'company.interrupted':
			'Servern avbröts mitt i ändringen. Det går inte att säga om den blev gjord: läs om sidan innan du försöker igen.',
		'company.not-found': 'Företaget finns inte här.',
		'company.name-missing': 'Företaget behöver ett namn.',
		'company.name-differs': 'Namnet är inte företagets.',
		'company.lock-held': 'Ett annat program har företagets bokföring öppen.',
		'company.currency-missing': 'Företaget behöver en valuta.',
		'company.deferral-unknown': 'Anståndsregeln finns inte.',
		'company.vat-period-unknown':
			'Momsen redovisas per månad, kvartal eller räkenskapsår, eller inte alls.',
		'company.vat-start-invalid':
			'Momsen redovisas från den första dagen i en månad, tidigast 1970.',
		'company.vat-start-fixed': 'En momsdeklaration har tagits fram, så startdagen kan inte ändras.',
		'company.vat-account-invalid':
			'Kontot går inte att använda här: det är en rubrik, förs i en annan valuta, hör själv till en momsruta eller är inget balanskonto.',
		'company.language-unknown': 'Språket finns inte.',
		'company.language-mismatch': 'Servern kör ett annat språk än företagets.',
		'company.not-gnucash-se': 'Boken är inte en GnuCash SE-bok.',
		'company.legal-form-unknown': 'Ett företag är här ett aktiebolag eller en enskild firma.',
		'account.not-found': 'Kontot finns inte.',
		'account.number-taken': 'Kontonumret används redan.',
		'account.in-use': 'Kontot används och kan inte tas bort.',
		'account.has-children': 'Kontot har underkonton och kan inte tas bort.',
		'account.name-missing': 'Kontot behöver ett namn.',
		'account.type-unknown': 'Kontotypen finns inte.',
		'account.parent-not-found': 'Det överordnade kontot finns inte.',
		'account.parent-invalid': 'Kontot kan inte ligga under det kontot.',
		'account.in-template': 'Kontot används i en konteringsmall.',
		'account.vat-box-unknown': 'Det finns ingen sådan momsruta för ett konto.',
		'account.reporting-code-invalid':
			'En redovisningskod består av bokstäver och siffror, eller av ett par som 7411/7510. Mellan två koder ska det vara ett mellanslag.',
		'vat.nothing-chosen': 'Inget konto är valt.',
		'vat.period-not-found': 'Momsen redovisas inte för den perioden här.',
		'vat.return-not-found': 'Det finns ingen sådan momsdeklaration.',
		'vat.period-not-ended': 'Perioden är inte slut.',
		'vat.unchanged': 'Perioden är redovisad och inget har ändrats sedan dess.',
		'vat.moved-not-posted':
			'En verifikation som hör till perioden men har ett annat datum är inte bokförd. Bokför den först.',
		'vat.posting-refused': 'Perioden kan inte bokföras.',
		'vat.settlement-account-missing':
			'Det finns inget konto som momsen kan föras till. Välj ett i inställningarna eller lägg upp konto 2650.',
		'vat.rounding-account-missing':
			'Det finns inget konto som öresutjämningen kan föras till. Välj ett i inställningarna eller lägg upp konto 3740.',
		'vat.currency-not-sek': 'Företaget har inte svenska kronor som valuta.',
		'vat.organisation-number-missing':
			'Organisationsnumret saknas eller har inte tio siffror. Ange det i inställningarna.',
		'vat.check-failed': 'Deklarationen klarar inte Skatteverkets kontroller.',
		'vat.suggestions-missing': 'Servern har inga förslag på momsrutor.',
		'sru.no-form': 'Företaget har ingen blankett här. Ange först vilken företagsform det har.',
		'sru.suggestions-missing': 'Servern har ingen tabell med redovisningskoder för blanketten.',
		'sru.nothing-chosen': 'Inget konto är valt.',
		'sru.stopped': 'Filerna kan inte göras som det är nu. Se vad som hindrar.',
		'sru.unchanged': 'De senaste filerna för året säger redan det som bokföringen säger.',
		'sru-filing.not-found': 'Det finns inga sådana filer.',
		'system-documentation.changed':
			'Dokumentationen har ändrats sedan den visades. Läs om den och försök igen.',
		'system-documentation.unchanged':
			'Dokumentationen säger samma sak som den senast sparade versionen.',
		'system-documentation.not-found': 'Den versionen av systemdokumentationen finns inte.',
		'system-documentation.note-too-long': 'En egen uppgift får vara högst 4000 tecken.',
		'system-documentation.note-invalid': 'En egen uppgift är vanlig text, utan styrtecken.',
		'system-documentation.too-large': 'Systemdokumentationen är för stor för att sparas.',
		'system-documentation.unavailable': 'Servern saknar texterna till systemdokumentationen.',
		'system-documentation.unreadable': 'Den sparade versionen går inte att läsa.',
		'sru-file.not-found': 'Filerna heter INFO.SRU och BLANKETTER.SRU.',
		'report-layout.unknown': 'Rapportuppställningen finns inte.',
		'report-layout.invalid': 'Rapportuppställningen går inte att använda.',
		'report-layout.missing': 'Servern saknar rapportuppställningar.',
		'report.too-large': 'Rapporten är för stor för att göras i ett stycke. Välj en kortare period.',
		'pdf.unavailable': 'Servern kan inte göra PDF: Typst är inte installerat.',
		'pdf.failed': 'Det gick inte att göra en PDF av rapporten.',
		'pdf.too-slow': 'Rapporten tog för lång tid att göra. Välj en kortare period.',
		'chart.not-empty': 'Företaget har redan konton. En kontoplan läses bara in i en tom kontoplan.',
		'chart.template-unknown': 'Den kontoplanen finns inte att läsa in.',
		'chart.template-unreadable': 'Kontoplanens fil går inte att läsa på servern.',
		'chart.template-invalid': 'Kontoplanens fil innehåller något som inte går att läsa in.',
		'chart-edition.day-invalid': 'Kontoplanen byts från första dagen i ett räkenskapsår.',
		'chart-edition.year-closed': 'Räkenskapsåret är avslutat. Välj ett år som inte är avslutat.',
		'chart-edition.day-before-edition':
			'Kontoplanen har redan bytts från den dagen eller en senare. Nästa byte måste gälla från en senare dag.',
		'chart-edition.name-not-in-plan':
			'Ett konto som valts för nytt namn har inget nytt namn i planen. Läs in planen igen.',
		'chart-edition.replacement-not-in-plan':
			'Ett konto som valts att ersättas finns inte bland de konton som kan ersättas. Läs in planen igen.',
		'chart-edition.replacement-invalid':
			'Ersättningskontot går inte att använda. Välj ett konto som finns kvar efter bytet, som inte är en rubrik och som är av samma slag (balans eller resultat).',
		'chart-edition.replacement-vat':
			'Saldot kan inte flyttas, för kontona hör till olika rutor i momsdeklarationen och beloppet skulle räknas som moms. Lämna ersättningskontot tomt och för om saldot för hand.',
		'chart-edition.names-too-long':
			'Kontots tidigare namn är för långa för att sparas. Låt kontot behålla sitt namn.',
		'chart-edition.replacement-currency':
			'Ett konto i en annan valuta än företagets kan inte ersättas här.',
		'chart-edition.balances-posted':
			'Dagen för bytet är redan bokförd, så saldon kan inte flyttas den dagen. Byt utan ersättningskonton för konton med saldo, eller välj ett senare år.',
		'chart-edition.failed': 'Kontoplanen kunde inte bytas. Ingenting ändrades.',
		'documents.unavailable': 'Företaget har ingen plats för underlag på servern.',
		'document.not-found': 'Underlaget finns inte.',
		'document.name-missing': 'Underlaget behöver ett namn.',
		'document.file-missing': 'Filen kom inte på plats. Försök ladda upp den igen.',
		'document.file-unreadable': 'Filen går inte att läsa, eller är inte vad den var.',
		'document.linked': 'Underlaget hör redan till verifikationen.',
		'document.not-linked': 'Underlaget hör inte till den verifikationen.',
		'document.posted':
			'Underlaget hör till en bokförd verifikation och sparas med den. Det kan markeras som felaktigt där.',
		'document.not-posted':
			'Verifikationen är inte bokförd. Koppla loss underlaget från den i stället.',
		'document.struck': 'Underlaget är redan markerat som felaktigt där.',
		'document.of-import': 'Filen hör till en SIE-import och sparas med den.',
		'document.of-invoice': 'Filen är fakturans PDF och sparas med den.',
		'document.of-bank-statement': 'Filen är ett inläst kontoutdrag och sparas med det.',
		'sie.encoding-unknown': 'Teckenkoden finns inte att välja.',
		'sie.kind-unknown': 'En SIE-fil läses som företagets bokföring eller som verifikationer.',
		'sie.stopped': 'Filen kan inte importeras som den är. Granska den igen för att se varför.',
		'sie.not-confirmed': 'Det finns något i filen som måste bekräftas innan den importeras.',
		'sie.import-failed': 'Importen gick inte att genomföra. Inget har ändrats.',
		'sie-export.type-unknown': 'En SIE-fil är av typ 1, 2, 3 eller 4.',
		'sie-export.currency':
			'En SIE-fil har belopp med två decimaler, och företagets valuta har fler.',
		'sie-export.account-number':
			'Ett konto som skulle komma med i filen har ett kontonummer som inte bara består av siffror. Det går inte att skriva i en SIE-fil. Ändra kontonumret och försök igen.',
		'presence.not-found':
			'Servern vet inte längre att det här fönstret är öppet. Det rättar sig av sig självt när förbindelsen är tillbaka.',
		'sie.chart-missing': 'Servern har ingen kontoplan att hämta kontotyper från.',
		'document.reason-missing': 'Skriv varför underlaget är fel.',
		'template.not-found': 'Konteringsmallen finns inte.',
		'template.name-missing': 'Mallen behöver ett namn.',
		'template.name-invalid':
			'Namnet får vara högst 60 tecken, på en rad och utan blanksteg först eller sist.',
		'template.name-taken': 'Det finns redan en mall med det namnet.',
		'template.too-many': 'Företaget har redan så många mallar som det går att ha.',
		'template.too-few-lines': 'En mall behöver minst två rader.',
		'template.too-many-lines': 'En mall får ha högst 40 rader.',
		'template.share-invalid': 'Raden ska ha ett fast belopp, en procentsats eller resten.',
		'template.side-invalid': 'Raden ska stå i debet eller kredit.',
		'template.value-invalid': 'Värdet ska vara ett tal större än noll (procent högst 1000).',
		'template.rest-line': 'Precis en rad ska ta resten.',
		'template.too-large': 'Mallen innehåller mer text än som får plats.',
		'template.refused': 'Mallen gick inte att spara.',
		'voucher.not-found': 'Verifikationen finns inte.',
		'voucher.number-invalid':
			'Ett verifikationsnummer är en serie och ett nummer, eller bara ett nummer.',
		'voucher.unbalanced': 'Debet och kredit är inte lika.',
		'voucher.objects-invalid':
			'Ett objekt på en rad har ett nummer eller en kod som inte går att använda.',
		'voucher.too-few-lines': 'En verifikation behöver minst två rader.',
		'voucher.zero-line': 'En rad saknar belopp.',
		'voucher.of-vat-return':
			'Verifikationen för om momsen för en redovisad period. Den bokförs som den är och kan sedan rättas.',
		'voucher.vat-period-not-reported':
			'Momsen är inte redovisad för den perioden. Då gäller verifikationens datum.',
		'voucher.heading-account': 'Det går inte att bokföra på ett rubrikkonto.',
		'voucher.unknown-series': 'Verifikationsserien finns inte.',
		'voucher.posted': 'Verifikationen är bokförd och kan inte ändras, bara rättas.',
		'voucher.voided': 'Verifikationen är makulerad. Det går inte att göra något med den.',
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
		'account.in-bank': 'Kontot hör till ett bankkonto under Bank.',
		'account.in-invoicing':
			'Kontot används i faktureringen: i inställningarna, på en leverantör eller på en artikel.',
		'address.country-invalid': 'Landet skrivs med två bokstäver, som SE eller DE.',
		'article.name-missing': 'Artikeln behöver ett namn.',
		'article.not-found': 'Artikeln finns inte.',
		'article.number-taken': 'En annan artikel har det numret.',
		'customer.in-use': 'Kunden har fakturor och kan inte tas bort. Dölj den i stället.',
		'customer.name-missing': 'Kunden behöver ett namn.',
		'customer.not-found': 'Kunden finns inte.',
		'customer.number-taken': 'En annan kund har det numret.',
		'email.invalid': 'Det är ingen e-postadress.',
		'house-work.amount-invalid': 'Avdraget skrivs i hela kronor.',
		'house-work.association-invalid':
			'Det är inget organisationsnummer för en bostadsrättsförening.',
		'house-work.buyer-is-seller': 'Arbete åt sig själv ger inget avdrag.',
		'house-work.buyer-name-missing': 'Köparens namn saknas.',
		'house-work.buyer-twice': 'Samma person är med två gånger.',
		'house-work.claim-decided': 'Skatteverkets beslut är redan registrerat.',
		'house-work.claim-not-found': 'Begäran finns inte.',
		'house-work.currency': 'Med ROT eller RUT är fakturan i kronor.',
		'house-work.hours-missing': 'Skriv hur många timmar arbetet tog.',
		'house-work.seller-number-invalid':
			'Företagets organisationsnummer har fel kontrollsiffra. Det ändras i inställningarna.',
		'house-work.name-too-long': 'Begärans namn får ha högst 16 tecken.',
		'house-work.no-invoices': 'Välj minst en faktura.',
		'house-work.no-labour': 'Ingen rad avser arbete, och bara arbete ger avdrag.',
		'house-work.no-rate': 'Programmet vet inte vad avdraget var den dagen.',
		'house-work.not-claimable':
			'Det finns inget att begära för en av fakturorna. Läs in sidan på nytt.',
		'house-work.not-person': 'Bara en privatperson kan få ROT- eller RUT-avdrag.',
		'house-work.personal-number-invalid': 'Det är inget personnummer.',
		'house-work.personal-number-missing': 'Personnumret för den som får avdraget saknas.',
		'house-work.property-and-flat': 'Skriv antingen fastigheten eller bostadsrätten.',
		'house-work.property-missing':
			'Skriv fastighetsbeteckningen, eller föreningens nummer och lägenhetens.',
		'house-work.too-many': 'Fakturorna har fler än 100 köpare. Gör flera begäranden.',
		'house-work.too-much': 'Köparna får mer än vad arbetet ger i avdrag.',
		'house-work.work-missing': 'Välj typ av arbete.',
		'house-work.work-other-kind': 'Arbetet hör inte till det valda avdraget.',
		'house-work.work-unknown': 'Typen av arbete finns inte.',
		'invoice.account-missing':
			'Kontot för den här raden saknas i kontoplanen. Välj ett annat i fakturainställningarna.',
		'invoice.buyer-vat-missing': 'Köparens VAT-nummer behövs för den här momsen.',
		'invoice.buyer-vat-wrong': 'Köparens VAT-nummer passar inte den här momsen.',
		'invoice.credited-too-much': 'Det är mer än vad som är kvar att kreditera på raden.',
		'invoice.credits-missing': 'En kreditfaktura måste säga vilken faktura den gäller.',
		'invoice.customer-address-missing': 'Kundens adress saknas.',
		'invoice.customer-missing': 'Välj en kund.',
		'invoice.delivery-invalid':
			'Leveransens första dag kräver en sista dag som inte ligger före den.',
		'invoice.discount-invalid': 'Rabatten är mellan 0 och 100 procent.',
		'invoice.due-before-date': 'Förfallodagen är före fakturadatumet.',
		'invoice.existing': 'Fakturan ställdes ut i ett annat program, och PDF:en finns där.',
		'invoice.is-credit': 'Det går inte med en kreditfaktura.',
		'invoice.issued': 'Fakturan är utställd och kan inte ändras. Gör en kreditfaktura.',
		'invoice.no-lines': 'Fakturan har inga rader.',
		'invoice.no-such-line': 'Raden finns inte på fakturan.',
		'invoice.not-found': 'Fakturan finns inte.',
		'invoice.not-issued': 'Fakturan är ett utkast.',
		'invoice.nothing-left': 'Hela fakturan är redan krediterad.',
		'invoice.number-missing': 'Fakturans nummer saknas.',
		'invoice.number-taken': 'En annan faktura har det numret.',
		'invoice.open-invalid':
			'Det som är kvar att betala ska vara mer än noll och högst fakturans belopp.',
		'invoice.price-missing': 'Priset saknas.',
		'invoice.prices-with-vat': 'Priser med moms går bara att använda till privatpersoner.',
		'invoice.quantity-missing': 'Antalet saknas.',
		'invoice.rate-invalid': 'Kursen måste vara större än 0 och högst 10 000.',
		'invoice.rate-missing': 'Skriv vad valutan är värd i kronor.',
		'invoice.reminded': 'Kunden är påmind om fakturan.',
		'invoice.seat-missing':
			'Ett aktiebolag måste skriva sitt säte på fakturan. Fyll i det i fakturainställningarna.',
		'invoice.seller-address-missing': 'Företagets adress saknas i fakturainställningarna.',
		'invoice.seller-name-missing': 'Företagets namn saknas.',
		'invoice.seller-number-missing': 'Företagets organisationsnummer saknas.',
		'invoice.seller-vat-missing': 'Företagets VAT-nummer saknas i fakturainställningarna.',
		'invoice.text-missing': 'Raden saknar text.',
		'invoice.too-large': 'Beloppet är för stort.',
		'invoice.total-negative': 'Summan är mindre än noll. Gör en kreditfaktura.',
		'invoice.total-zero': 'Summan är noll.',
		'invoice.value-missing': 'Skriv vad beloppet är i bokföringen, i kronor.',
		'invoice.vat-missing': 'Välj moms för raden.',
		'voucher.of-invoice': 'Verifikationen hör till en faktura. Gör en kreditfaktura i stället.',
		'late-interest.rate-invalid': 'Räntesatsen måste vara större än 0 och högst 100 %.',
		'reference-rate.day-invalid': 'Referensräntan ändras den 1 januari och den 1 juli.',
		'reference-rate.twice': 'Samma halvår finns två gånger.',
		'reminder.before-last': 'Det finns en påminnelse med ett senare datum.',
		'reminder.fee-too-high': 'En påminnelseavgift får vara högst 60 kr.',
		'reminder.fee-with-compensation':
			'En påminnelseavgift får inte tas ut vid sidan av förseningsersättningen.',
		'reminder.compensation-consumer':
			'Förseningsersättning får bara begäras av företag och myndigheter, inte av privatpersoner.',
		'reminder.compensation-currency':
			'Förseningsersättningen är i kronor och kan bara begäras för en faktura i kronor.',
		'reminder.compensation-twice':
			'Förseningsersättningen är redan begärd i en tidigare påminnelse.',
		'reminder.not-found': 'Påminnelsen finns inte.',
		'reminder.not-last': 'Det finns en senare påminnelse.',
		'reminder.not-overdue': 'Fakturan är inte förfallen den dagen.',
		'reminder.nothing-open': 'Fakturan är betald.',
		'reminder.sent': 'Påminnelsen är skickad och kan inte tas bort.',
		'payment.amount-missing': 'Skriv hur mycket som betalades, i kronor.',
		'payment.amount-zero': 'Inget betalas. En kreditfaktura kvittas mot en faktura.',
		'payment.difference': 'Beloppet stämmer inte med fakturorna, räntan och avgiften.',
		'payment.invoice-twice': 'Samma faktura är med två gånger.',
		'payment.is-undone':
			'En återtagen betalning kan inte tas tillbaka. Registrera betalningen igen.',
		'payment.no-parts': 'Välj vilken faktura det gäller.',
		'payment.not-found': 'Betalningen finns inte.',
		'payment.nothing-open': 'Fakturan är redan reglerad.',
		'payment.offset-unbalanced': 'Lika mycket måste kvittas av kreditfakturorna som av fakturorna.',
		'payment.part-invalid': 'Mer än det som betalades för mycket kan inte ges tillbaka.',
		'payment.part-too-large': 'Det är mer än vad som är öppet på fakturan.',
		'payment.several-currencies': 'Det som kvittas måste vara i samma valuta.',
		'payment.several-customers': 'Fakturorna hör till olika kunder eller leverantörer.',
		'payment.undone': 'Betalningen är redan tillbakatagen.',
		'payment.voucher-differs':
			'Verifikationens belopp på kontot för kund- eller leverantörsskulder stämmer inte med fakturorna.',
		'payment.voucher-of-invoice': 'Verifikationen hör redan till en faktura.',
		'invoice.settled': 'Fakturan har betalningar. Ta tillbaka dem först.',
		'voucher.linked': 'Verifikationen är kopplad till en faktura. Ta bort kopplingen först.',
		'voucher.matched':
			'Verifikationen är avprickad mot kontoutdraget. Ta tillbaka avprickningen först, eller låt beloppet på bankkontot vara som det är.',
		'bank-account.not-found': 'Bankkontot finns inte.',
		'bank-line.not-found': 'Raden finns inte.',
		'bank-statement.not-found': 'Kontoutdraget finns inte.',
		'bank-match.not-found': 'Det som gjorts med raden finns inte kvar. Läs om sidan.',
		'bank.account-currency': 'Kontot är inte i företagets valuta.',
		'bank.account-in-use':
			'Kontoutdrag har lästs in för bankkontot, så kontot i bokföringen kan inte bytas och bankkontot kan inte tas bort. Det kan döljas.',
		'bank.account-taken': 'Ett annat bankkonto har redan det kontot i bokföringen.',
		'bank.failed': 'Det gick inte att spara.',
		'bank.layout-invalid': 'Kolumnvalet går inte ihop med filen.',
		'bank.layout-unknown': 'Det går inte att avgöra vilken kolumn som är vilken. Peka ut dem.',
		'bank.name-missing': 'Bankkontot behöver ett namn.',
		'bank.not-confirmed': 'Det finns något i filen som måste bekräftas först.',
		'bank.number-invalid': 'Det är inget kontonummer hos en bank.',
		'bank.number-taken': 'Ett annat bankkonto har redan det numret.',
		'bank.stopped': 'Filen kan inte läsas in som den är.',
		'bank.amount-differs':
			'Beloppet på bankkontot i verifikationen är inte det som tas av raderna.',
		'bank.amount-too-large': 'Det är mer än vad som är kvar av raden, eller åt andra hållet.',
		'bank.line-done': 'Raden är redan klar. Läs om sidan.',
		'bank.reason-missing': 'Skriv varför raden stryks.',
		'bank.several-accounts': 'En betalning gäller ett bankkonto.',
		'bank.voucher-matched': 'En rad på bankkontot är redan avprickad mot verifikationen.',
		'payment.loss-of-supplier': 'Bara en fordran på en kund kan skrivas av.',
		'voucher.of-supplier-invoice':
			'Verifikationen hör till en leverantörsfaktura. Ändra eller ta bort fakturan i stället.',
		'voucher.of-cash-closing':
			'Verifikationen har årets obetalda fakturor. Ta tillbaka den under Räkenskapsår i stället.',
		'cash-closing.not-found': 'Verifikationen med de obetalda fakturorna finns inte.',
		'cash-closing.nothing': 'Det finns inget kvar att bokföra vid slutet av det året.',
		'cash-closing.posted': 'Verifikationen är bokförd och kan inte tas tillbaka.',
		'cash-closing.too-early': 'Räkenskapsåret är inte slut än.',
		'cash-closing.used':
			'En av fakturorna har betalats eller krediterats sedan dess. Ta tillbaka det först.',
		'cash-closing.included':
			'Fakturan bokfördes vid årets slut. Ta tillbaka det under Räkenskapsår först, eller registrera en kreditfaktura.',
		'invoice.year-not-closed':
			'Fakturan var obetald vid årets slut och är inte bokförd. Bokför årets obetalda fakturor under Räkenskapsår först.',
		'payment.year-not-closed':
			'Fakturan var obetald vid årets slut och är inte bokförd. Bokför årets obetalda fakturor under Räkenskapsår först.',
		'invoice-settings.method-used':
			'Det finns redan fakturor från den tiden, bokförda med den andra metoden.',
		'invoice-settings.method-within-year': 'Metoden byts den dag ett räkenskapsår börjar.',
		'document.of-supplier-invoice':
			'Underlaget hör till en leverantörsfaktura. Ändra eller ta bort fakturan i stället.',
		'voucher.of-payment':
			'Verifikationen hör till en betalning. Ta tillbaka betalningen i stället.',
		'invoicing.failed': 'Det gick inte att spara. Ingenting är ändrat.',
		'language.invalid': 'Språket är svenska eller engelska.',
		'logo.not-an-image': 'Logotypen ska vara en bild i PNG eller JPEG.',
		'logo.not-found': 'Det finns ingen logotyp.',
		'logo.too-large': 'Bilden är för stor.',
		'number-format.begun': 'Numreringen har börjat, så det första numret kan inte ändras.',
		'number-format.brace': 'En klammer { eller } saknar sin motsvarighet.',
		'number-format.character': 'Formatet innehåller ett tecken som inte får vara med.',
		'number-format.empty': 'Skriv hur numret ska se ut, till exempel {nr}.',
		'number-format.first-invalid': 'Det första numret ska vara mellan 1 och 999999999.',
		'number-format.no-number': 'Formatet måste innehålla löpnumret: {nr}.',
		'number-format.not-here': 'En av variablerna går bara att använda i fakturanummer.',
		'number-format.too-long': 'Formatet är för långt.',
		'number-format.two-numbers': 'Löpnumret {nr} får bara vara med en gång.',
		'number-format.unknown-variable': 'Formatet innehåller en variabel som inte finns.',
		'payment-days.invalid': 'Antalet dagar måste vara ett helt tal, högst 365.',
		'payment.bankgiro-invalid': 'Bankgironumret stämmer inte. Kontrollera siffrorna.',
		'payment.bic-invalid': 'BIC-koden stämmer inte. Den har 8 eller 11 tecken.',
		'payment.iban-invalid': 'IBAN-numret stämmer inte. Kontrollera siffrorna.',
		'payment.plusgiro-invalid': 'Det är inget plusgironummer.',
		'supplier-invoice.account-missing': 'Välj ett konto för raden.',
		'supplier-invoice.amount-missing': 'Bara en rad kan vara utan belopp.',
		'supplier-invoice.credited': 'Fakturan har en kreditfaktura. Ta bort den först.',
		'supplier-invoice.date-missing': 'Skriv fakturans datum.',
		'supplier-invoice.difference': 'Raderna och momsen blir inte fakturans belopp.',
		'supplier-invoice.no-lines': 'Fakturan behöver en rad med konto.',
		'supplier-invoice.no-vat-there': 'Det finns ingen moms att skriva för det valda momssättet.',
		'supplier-invoice.nothing-left': 'Inget är kvar av beloppet till raden som saknar belopp.',
		'supplier-invoice.number-missing': 'Skriv fakturans nummer.',
		'supplier-invoice.other-currency': 'Fakturan som krediteras är i en annan valuta.',
		'supplier-invoice.other-supplier': 'Fakturan som krediteras är från en annan leverantör.',
		'supplier-invoice.posted':
			'Fakturan är bokförd och kan inte ändras. Ta bort den och registrera den på nytt.',
		'supplier-invoice.supplier-missing': 'Välj en leverantör.',
		'supplier-invoice.total-missing': 'Skriv fakturans belopp.',
		'supplier-invoice.vat-missing': 'Välj moms för raden.',
		'supplier-invoice.voided': 'Fakturan är tillbakatagen.',
		'supplier.in-use': 'Leverantören har fakturor och kan inte tas bort. Dölj den i stället.',
		'supplier.name-missing': 'Leverantören behöver ett namn.',
		'supplier.not-found': 'Leverantören finns inte.',
		'supplier.number-taken': 'En annan leverantör har det numret.',
		'vat-code.unknown': 'Momssatsen finns inte.',
		'vat-number.invalid': 'Det är inget VAT-nummer.',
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
