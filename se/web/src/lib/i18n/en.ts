// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Messages } from './sv';

/** The English texts. A text that sv.ts has and this lacks does not compile. */
export const en: Messages = {
	app: {
		name: 'GnuCash SE',
		tagline: 'Bookkeeping for Swedish companies',
		skipToContent: 'Skip to the content',
		loading: 'Loading …',
		notifications: 'Notifications',
		source: 'Source code',
		notices: 'Third-party software and licences',
		license: 'Free software under AGPL-3.0-or-later'
	},
	nav: {
		main: 'Main menu',
		overview: 'Overview',
		vouchers: 'Vouchers',
		documents: 'Documents',
		newVoucher: 'New voucher',
		accounts: 'Chart of accounts',
		templates: 'Voucher templates',
		posting: 'Post',
		invoices: 'Invoices',
		payments: 'Payments',
		reminders: 'Reminders',
		houseWork: 'ROT and RUT',
		customers: 'Customers',
		articles: 'Articles',
		receivables: 'Accounts receivable',
		supplierInvoices: 'Invoices from suppliers',
		toPay: 'To pay',
		suppliers: 'Suppliers',
		payables: 'Accounts payable',
		ledger: 'General ledger',
		trialBalance: 'Trial balance',
		balanceReport: 'Balance report',
		resultReport: 'Result report',
		vat: 'VAT',
		sru: 'Tax return',
		journal: 'Journal',
		history: 'Processing history',
		fiscalYears: 'Fiscal years',
		bank: 'Bank',
		sie: 'SIE import',
		sieExport: 'SIE export',
		systemDocumentation: 'System documentation',
		sent: 'Sent',
		groups: {
			books: 'Bookkeeping',
			sales: 'Sales',
			purchases: 'Purchases',
			reports: 'Reports',
			registers: 'Registers',
			system: 'System'
		},
		reports: 'Reports',
		settings: 'Settings',
		components: 'Components',
		toggleSidebar: 'Show or hide the sidebar'
	},
	live: {
		label: 'Working at the same time',
		state: {
			off: 'No company is open',
			connecting: 'Connecting …',
			live: 'What others do is shown at once',
			away: 'The connection was lost. Connecting again …',
			refused: 'What others do is not shown at once right now. Load the page again to see it.'
		},
		others: (count: number) => (count === 1 ? '1 other is here' : `${count} others are here`),
		alone: 'Nobody else has the company open right now.',
		hereNow: 'In the company now',
		and: (names: string[]) =>
			names.length <= 1
				? (names[0] ?? '')
				: `${names.slice(0, -1).join(', ')} and ${names[names.length - 1]}`,
		viewing: {
			voucher: 'Looking at a voucher',
			invoice: 'Looking at a customer invoice',
			supplierInvoice: 'Looking at a supplier invoice',
			settings: 'Looking at the settings'
		},
		editing: {
			voucher: 'Changing a voucher',
			invoice: 'Changing a customer invoice',
			supplierInvoice: 'Changing a supplier invoice',
			settings: 'Changing the settings'
		},
		goThere: (name: string) => `Go to where ${name} is`,
		alsoOpen: (names: string) => `${names} also has this open.`,
		alsoEditing: (names: string) =>
			`${names} is changing this right now. If you both save, the one who saves last chooses how the changes go together.`,
		ownOther: 'You have this open in another window too.',
		ownOtherEditing: 'You are changing this in another window too.',
		somebody: 'Somebody else',
		you: 'You (in another window)',
		changedElsewhere: (who: string) =>
			`${who} changed this after you opened it. What is here is no longer what is saved. If you read it again, what you have changed is lost.`,
		keptOnTop: (who: string) =>
			`${who} changed the company's details. What you have changed here is still on top.`,
		changedList: 'The list has changed since it was read.',
		readAgain: 'Read again',
		collision: {
			title: (who: string) => `${who} changed the voucher`,
			taken: (who: string) => `${who} changed the voucher. The new version is shown.`,
			intro:
				'What is saved is no longer what you started from. Choose what is to hold before you save.',
			part: 'Part',
			theirs: 'Saved now',
			mine: 'With you',
			parts: {
				date: 'Date',
				series: 'Series',
				text: 'Text',
				vatPeriod: 'VAT period',
				lines: 'Lines'
			},
			untouched: 'Not changed here',
			noLines: 'No lines',
			takeTheirs: 'Use what is saved',
			takeTheirsHelp: 'What you have changed here is lost.',
			keepMine: 'Put my changes on top',
			keepMineHelp:
				'What only the other one changed is kept. Where you both changed the same thing, your version holds. Nothing is saved until you press Save.',
			kept: 'Your changes are on top of the saved version. Check it and save.',
			removedTitle: 'The voucher has been removed',
			removed: (who: string) =>
				`${who} removed the voucher while you had it open. What you have written is still here.`,
			asNew: 'This is saved as a new voucher.',
			keepAsNew: 'Save as a new voucher',
			leave: 'Leave the page',
			postedTitle: 'The voucher has been posted',
			posted: (who: string) =>
				`${who} posted the voucher while you had it open. It can no longer be changed, only corrected.`
		}
	},
	session: {
		signIn: 'Sign in',
		username: 'User name',
		password: 'Password',
		showPassword: 'Show the password',
		forgotten: 'Forgotten your password? Ask an administrator for a link to choose a new one.',
		passwordChosen: 'The password is saved. Sign in with it.',
		choosePasswordTitle: 'Choose a password',
		choosePassword:
			'You choose the password yourself, and nobody else gets to see it. Let the browser or a password manager suggest and save it if you like.',
		newPassword: 'New password',
		passwordRule: 'At least 12 characters.',
		savePassword: 'Save the password',
		linkInvalidTitle: 'The link is no longer good',
		linkInvalid:
			'The link has been used, has been replaced by a newer one or is too old. Ask an administrator for a new one.',
		toSignIn: 'To the sign-in',
		companies: 'Companies',
		chooseCompany: 'Choose a company',
		noCompanies: 'You have no role in any company yet. Ask an administrator to add you.',
		allCompanies: 'All companies',
		switchCompany: 'Switch company',
		companyStates: {
			ready: 'Ready',
			loading: 'Being read',
			resting: 'Resting, read in when it is opened',
			unavailable: 'Cannot be opened right now'
		},
		signedInAs: 'Signed in as',
		signOut: 'Sign out',
		signedOut: 'You are signed out.',
		needsLoginTitle: 'Sign in',
		needsLogin: 'This browser is not signed in to GnuCash SE.',
		howTo:
			'Run the command below on the computer where GnuCash SE runs. It opens the web client, signed in.',
		howToPrint:
			'Where there is no screen the command writes an address instead. Open it in this browser within five minutes.',
		endedTitle: 'The session has ended',
		ended:
			'The server was restarted, or the session was left unused for too long. What you had begun is still here in the browser.',
		codeInvalidTitle: 'The code is not valid',
		codeInvalid:
			'The one-time code in the address has been used already or is too old. Ask for a new one with the command below.',
		retry: 'Try again',
		orThrough: 'Or sign in with the account you have with the organisation.',
		signInThrough: (service: string) => `Sign in with ${service}`,
		signInErrors: {
			unavailable:
				'The sign-in service could not be reached or did not answer as expected. Try again in a while.',
			denied: 'The sign-in was broken off at the sign-in service.',
			expired: 'The sign-in took too long or was begun in another browser. Try again.',
			invalid:
				'What the sign-in service answered was not accepted. Try again, and tell an administrator if it happens again.',
			'no-user':
				'The sign-in service knows you, but you have no user here. Ask an administrator to add you.',
			disabled: 'Your user is disabled. Contact an administrator.',
			busy: 'Many are signing in right now. Try again shortly.',
			'proxy-no-user':
				"You are signed in at the server's sign-in, but you have no user here. Ask an administrator to add you.",
			'proxy-disabled': 'Your user is disabled. Contact an administrator.'
		},
		roles: {
			administrator: 'Administrator',
			accountant: 'Accountant',
			clerk: 'Clerk',
			reader: 'Reader'
		}
	},
	company: {
		loadingTitle: 'The company is being loaded',
		loading: 'The server is reading the books. For large books this can take a while.',
		reloadTitle: 'The server needs a restart',
		reload: 'The books have to be read again before work can go on.',
		organisationNumber: 'Organisation number',
		currency: 'Currency',
		fiscalYearStart: 'The fiscal year starts',
		postedThrough: 'Posted through',
		nothingPosted: 'Nothing is posted yet',
		defaultSeries: 'Voucher series',
		shortcuts: 'Shortcuts'
	},
	accounts: {
		title: 'Chart of accounts',
		add: 'New account',
		search: 'Search accounts',
		searchPlaceholder: 'Number or name',
		showHidden: 'Show hidden accounts',
		caption: (from: string, to: string) => `Accounts with balances for the period ${from} to ${to}`,
		number: 'Number',
		name: 'Name',
		type: 'Type',
		currency: 'Currency',
		balance: 'Balance',
		actions: 'Actions',
		parent: 'Placed under',
		noParent: 'Nothing (at the top)',
		description: 'Description',
		placeholder: 'Heading account',
		placeholderHelp: 'A heading account gathers other accounts and takes no entries.',
		hidden: 'Hidden',
		hiddenHelp: 'A hidden account is not offered when an account is chosen.',
		numberHelp: 'For example 1930.',
		currencyHelp: "Leave empty for the company's currency. Cannot be changed afterwards.",
		vatBox: 'VAT box',
		noVatBox: 'None',
		vatBoxHelp: 'The box of the VAT return that the amounts of the account are counted in.',
		reportingCode: 'Reporting code (SRU)',
		reportingCodeShort: 'SRU',
		reportingCodeHelp:
			'Codes for the income tax return, e.g. 7410. Several are separated by spaces. A pair such as 7411/7510 has one code for a balance above zero and one for a balance below.',
		reviewVatBoxes: 'VAT boxes',
		reviewSruCodes: 'Reporting codes',
		updateChart: 'Update the chart of accounts',
		leftChartBadge: (day: string) => `Not in the chart from ${day}`,
		replacedBy: (account: string) => `Replaced by ${account}`,
		earlierName: (name: string, until: string) => `Was called ${name} before ${until}`,
		headingBadge: 'Heading',
		hiddenBadge: 'Hidden',
		edit: (account: string) => `Change ${account}`,
		remove: (account: string) => `Remove ${account}`,
		addTitle: 'New account',
		editTitle: (account: string) => `Change account ${account}`,
		formDescription: 'Fields marked with * are required.',
		removeTitle: (account: string) => `Remove account ${account}?`,
		removeBody:
			'The account is taken out of the chart. An account that is in use cannot be removed.',
		added: (account: string) => `Account ${account} was added.`,
		saved: (account: string) => `Account ${account} was saved.`,
		removed: (account: string) => `Account ${account} was removed.`,
		empty: 'The chart of accounts is empty.',
		chart: {
			title: 'Choose a chart of accounts',
			intro:
				'The chart of accounts is empty. Read a ready-made chart here, or add accounts one by one with New account.',
			legend: 'Chart of accounts to read',
			load: 'Read the chart of accounts',
			loading: 'The chart of accounts is being read …',
			loaded: (count: number) => `${count} accounts were read.`,
			skipped: (numbers: string) =>
				`Account numbers that were in the template twice were read once: ${numbers}.`
		},
		noMatch: 'No account matches the search.',
		count: (shown: number, total: number) => `${shown} of ${total} accounts`,
		nameMissing: 'The account needs a name.',
		types: {
			asset: 'Asset',
			bank: 'Bank',
			cash: 'Cash',
			receivable: 'Receivables',
			payable: 'Payables',
			liability: 'Liability',
			equity: 'Equity',
			income: 'Income',
			expense: 'Expense',
			other: 'Other'
		}
	},
	vouchers: {
		title: 'Vouchers',
		newTitle: 'New voucher',
		editTitle: 'Change voucher',
		viewTitle: (voucher: string) => `Voucher ${voucher}`,
		formDescription: 'Fields marked with * are required. Ctrl+Enter saves.',
		date: 'Date',
		dateHelp: 'Short forms: 15, 15/1, + and −.',
		series: 'Series',
		text: 'Text',
		linesCaption: 'The lines of the voucher',
		row: 'Line',
		account: 'Account',
		accountName: 'Name',
		lineText: 'Line text',
		foreign: "In the account's currency",
		sum: 'Total',
		difference: 'Difference',
		balanced: 'Debit and credit are equal.',
		debitLarger: (amount: string) => `Difference ${amount}: debit is larger.`,
		creditLarger: (amount: string) => `Difference ${amount}: credit is larger.`,
		addLine: 'New line',
		removeLine: (row: number) => `Remove line ${row}`,
		save: 'Save the voucher',
		saved: 'The voucher was saved.',
		changed: 'The change was saved.',
		removed: 'The voucher was removed.',
		remove: 'Remove the voucher',
		removeTitle: 'Remove the voucher?',
		removeBody: 'A voucher that is not posted can be removed. This cannot be undone.',
		locked: (date: string) => `The date is in a period that is already posted (through ${date}).`,
		problemsTitle: 'The voucher cannot be saved yet',
		problemOnRow: (row: number, problem: string) => `Line ${row}: ${problem}`,
		problems: {
			'line.account-missing': 'The line has no account.',
			'line.account-unknown': 'Nothing can be entered on that account.',
			'line.amount-missing': 'The line has no amount.',
			'line.amount-invalid': 'The amount has to be a number greater than zero.',
			'line.both-sides': 'The line has an amount in both debit and credit.',
			'line.foreign-missing': "The amount in the account's currency is missing.",
			'line.foreign-invalid':
				"The amount in the account's currency has to be a number greater than zero."
		},
		noAccount: 'No account matches.',
		draftRestored: 'What you had begun is still here.',
		clear: 'Clear',
		posted: 'Posted',
		draft: 'Draft',
		postedNote: 'A posted voucher cannot be changed, only corrected.',
		of: {
			invoice: 'Invoice',
			'supplier-invoice': 'Invoice from a supplier',
			payment: 'Payment',
			'cash-closing': 'Unpaid invoices of the year'
		},
		ofNote: {
			invoice:
				'The voucher belongs to an invoice and is not changed by itself. An issued invoice is corrected with a credit note.',
			'supplier-invoice':
				'The voucher belongs to an invoice from a supplier and is not changed by itself. Change or remove the invoice instead.',
			payment:
				'The voucher belongs to a payment and is not changed by itself. Undo the payment instead.',
			'cash-closing':
				'The voucher has the invoices that were not paid at the end of the year and is not changed by itself. Take it back under Fiscal years instead.'
		},
		voided: (program?: string) => (program ? `Voided in ${program}` : 'Voided'),
		voidedNote:
			'The voucher was voided when the books were moved here. It keeps its number, so that the numbering is unbroken, but has no amounts.',
		entered: 'Entered',
		corrects: 'Corrects',
		correctedBy: 'Corrected by',
		replaces: 'Replaces',
		backToList: 'To the list of vouchers',
		list: {
			caption: 'Vouchers, the latest first',
			search: 'Search',
			searchPlaceholder: 'Text, amount or A 12',
			searchHelp: 'A text, an amount, or a voucher number such as A 12 or #12.',
			searchedText: (text: string) => `Searching for the text “${text}”.`,
			searchedAmount: (amount: string) => `Searching for the amount ${amount}.`,
			searchedVoucher: (voucher: string) => `Searching for voucher number ${voucher}.`,
			from: 'From',
			to: 'Through',
			status: 'Status',
			all: 'All',
			onlyDrafts: 'Drafts',
			onlyPosted: 'Posted',
			allSeries: 'All series',
			account: 'Account',
			number: 'Number',
			amount: 'Amount',
			empty: 'No vouchers.',
			noMatch: 'No vouchers match the selection.',
			more: 'Show more',
			shown: (count: number) => `${count} vouchers shown`,
			open: (voucher: string) => `Open ${voucher}`
		}
	},
	documents: {
		title: 'Supporting documents',
		none: 'No supporting documents.',
		choose: 'Choose files',
		photograph: 'Take a photo',
		dropHelp: 'Or drop files on the page, or paste a picture.',
		dropNow: 'Drop the files to add them.',
		atMost: (size: string) => `At most ${size} per file.`,
		pastedName: (moment: string, ending: string) => `Pasted ${moment}.${ending}`,
		emptyFile: 'The file is empty.',
		tooLarge: (size: string) => `The file is too large. At most ${size} per file.`,
		sending: 'Files being uploaded',
		sendingCount: (count: number) =>
			count === 1 ? 'Uploading 1 file.' : `Uploading ${count} files.`,
		progressOf: (name: string) => `Upload of ${name}`,
		retry: 'Try again',
		giveUp: (name: string) => `Cancel ${name}`,
		added: (name: string) => `${name} was added.`,
		showing: (name: string) => `The document ${name}`,
		openAlone: 'Open in a new tab',
		save: 'Download',
		broken: 'The file cannot be shown.',
		pdfElsewhere: 'This browser does not show PDF files in the page. Open the file in a new tab.',
		notShown: 'Files of this kind are not shown in the browser. Download the file to open it.',
		sameFile: 'The same file is already here:',
		sameInInbox: (name: string) => `${name}, not entered.`,
		unlink: 'Take off',
		unlinkOne: (name: string) => `Take ${name} off the voucher`,
		unlinked: (name: string) => `${name} is no longer on the voucher.`,
		removeOne: (name: string) => `Delete ${name}`,
		removed: (name: string) => `${name} was deleted.`,
		notLinked: (name: string) => `${name} could not be put on the voucher.`,
		strike: 'Mark as wrong',
		strikeOne: (name: string) => `Mark ${name} as wrong`,
		strikeTitle: 'Mark the document as wrong',
		strikeBody: (name: string) =>
			`${name} is on a posted voucher and is therefore not taken away. It is shown struck out, with who did it, when and why.`,
		struck: 'Wrong.',
		struckBy: (moment: string, who: string) => (who ? `${who}, ${moment}:` : `${moment}:`),
		struckDone: 'The document is marked as wrong.',
		intro:
			'Documents that are not entered yet. Choose one and enter the voucher beside it, or put it on one that exists.',
		view: 'Show',
		viewInbox: 'The inbox',
		viewAll: 'All documents',
		search: 'Search names and notes',
		inboxEmpty: 'The inbox is empty.',
		noMatch: 'No documents match the selection.',
		include: (name: string) => `Include ${name} on the same voucher`,
		includeShort: 'Include',
		together: (count: number) =>
			count === 1 ? 'One more document goes with it.' : `${count} more documents go with it.`,
		register: 'New voucher',
		existing: 'Existing voucher',
		find: 'Search for a voucher',
		foundVouchers: 'Vouchers that match, the latest first.',
		withoutDocuments: 'The latest vouchers without documents.',
		link: 'Put here',
		linkTo: (voucher: string) => `Put here: ${voucher}`,
		linked: (name: string, voucher: string) => `${name} is now on ${voucher}.`,
		unposted: 'the preliminary voucher',
		addedAt: 'Uploaded',
		addedBy: (moment: string, who: string) => (who ? `${moment} by ${who}` : moment),
		on: 'Is on',
		onNone: 'No voucher',
		name: 'Name',
		note: 'Note',
		edit: 'Change name and note',
		editTitle: 'Name and note',
		editBody: 'The file is never changed, only what it is called here.',
		changed: 'The details were saved.',
		choosePrompt: 'Choose a document to look at it and enter it.',
		waiting: 'Documents in the inbox',
		count: (count: number) => (count === 1 ? '1 document' : `${count} documents`),
		filter: 'Documents',
		filterAll: 'All',
		filterWith: 'With documents',
		filterWithout: 'Without documents'
	},
	templates: {
		title: 'Voucher templates',
		intro:
			'A voucher template is a voucher to start from: accounts, and how an amount is spread over them. Choose a template when entering a voucher, or write /name and an amount on the quick line.',
		add: 'New template',
		caption: 'Voucher templates, by name',
		name: 'Name',
		text: 'Voucher text',
		series: 'Series',
		defaultSeries: 'The default series',
		lines: 'Lines',
		edit: (name: string) => `Change the template ${name}`,
		remove: (name: string) => `Remove the template ${name}`,
		addTitle: 'New voucher template',
		editTitle: (name: string) => `Change the template ${name}`,
		formDescription:
			'Fields marked with * must be filled in. Exactly one line takes the rest, so that the voucher always balances.',
		nameHelp: 'At most 60 characters. It is the name that is written after / on the quick line.',
		linesCaption: 'The lines of the template',
		row: 'Row',
		account: 'Account',
		accountName: 'Name',
		share: 'Share',
		shares: {
			amount: 'Fixed amount',
			percent: 'Percent',
			rest: 'The rest'
		},
		side: 'Side',
		value: 'Value',
		lineText: 'Line text',
		addLine: 'New line',
		removeLine: (row: number) => `Remove row ${row}`,
		problemsTitle: 'The template cannot be saved yet',
		problems: {
			'name-missing': 'The template needs a name.',
			'name-too-long': 'The name is at most 60 characters.',
			'too-few-lines': 'A template needs at least two lines.',
			'too-many-lines': 'A template has at most 40 lines.',
			'rest-line': 'Exactly one line is to take the rest.',
			'account-missing': 'The line has no account.',
			'value-invalid': 'The value is to be a number above zero (a percentage at most 1000).'
		},
		added: (name: string) => `The template ${name} was added.`,
		saved: (name: string) => `The template ${name} was saved.`,
		removed: (name: string) => `The template ${name} was removed.`,
		removeTitle: (name: string) => `Remove the template ${name}?`,
		removeBody: 'The template is removed. Vouchers that were made with it are not affected.',
		empty: 'There are no voucher templates yet.',
		accountGone: 'The account is gone',
		use: 'Use a voucher template',
		template: 'Template',
		choose: 'Choose a template',
		amount: 'Amount to spread',
		amountHelp: 'Leave it empty to get the accounts only.',
		apply: 'Use the template',
		amountInvalid: 'The amount is to be a number above zero.',
		chooseFirst: 'Choose a template first.',
		applied: (name: string) => `The template ${name} is in the table.`,
		saveAs: 'Save as template'
	},
	reports: {
		controls: 'What the report is of',
		period: 'Period',
		from: 'From',
		to: 'Through',
		fiscalYear: (from: string, to: string) => `The fiscal year ${from} – ${to}`,
		thisMonth: 'This month',
		lastMonth: 'Last month',
		customPeriod: 'Another period',
		periodInvalid: 'The period is two dates, the first not after the second.',
		includeDrafts: 'Include vouchers not posted',
		more: 'Show more',
		all: 'Read all the lines',
		noEntries: 'No posted entries in the period.',
		noEntriesWithDrafts: 'No entries in the period.',
		voucher: 'Voucher',
		unposted: 'Not posted',
		counterAccounts: 'Against',
		inCurrency: (currency: string) => `In ${currency}`,
		opening: 'Opening balance',
		closing: 'Closing balance',
		periodSums: 'Debits and credits of the period',
		openVoucher: (voucher: string, date: string) => `Open the voucher ${voucher} of ${date}`,
		ledgerCaption: (account: string) => `The ledger of account ${account}`,
		ledger: {
			title: 'General ledger',
			account: 'Account',
			allAccounts: 'All accounts',
			oneAccount: 'One account',
			mode: 'Show',
			chooseAccount:
				'Choose an account to see its entries, or show all the accounts one after the other.',
			previous: 'The account before',
			next: 'The next account',
			shown: (accounts: number, lines: number) =>
				`${accounts} accounts and ${lines} lines are shown`,
			linesShown: (lines: number) => `${lines} lines are shown`
		},
		trialBalance: {
			title: 'Trial balance',
			caption: (from: string, to: string) => `Trial balance for the period ${from} to ${to}`,
			openingColumn: 'Opening balance',
			closingColumn: 'Closing balance',
			sum: 'Sum',
			openLedger: (account: string) => `The ledger of ${account}`,
			count: (accounts: number) => `${accounts} accounts`
		},
		statements: {
			balanceTitle: 'Balance report',
			resultTitle: 'Result report',
			caption: (title: string, from: string, to: string) =>
				`${title} for the period ${from} to ${to}`,
			item: 'Heading and account',
			compare: 'Compare with the year before',
			showAccounts: 'Show accounts',
			unbalancedTitle: 'The report does not balance',
			unbalanced: (amount: string) =>
				`Assets differ from equity and liabilities by ${amount}. Check the books.`,
			columns: {
				opening: 'Opening balance',
				period: 'Period',
				closing: 'Closing balance',
				'previous-closing': 'Closing balance the year before',
				year: 'Year to date',
				'previous-period': 'Period the year before',
				'previous-year': 'Year to date the year before'
			}
		},
		journal: {
			title: 'Journal',
			intro: 'The vouchers in the order they were entered.',
			caption: 'Vouchers in the order of entry',
			order: 'No.',
			entered: 'Entered',
			shown: (count: number) => `${count} vouchers are shown`
		}
	},
	vat: {
		title: 'VAT',
		intro:
			'The VAT is worked out from the VAT boxes of the accounts, period by period. When a period is reported the VAT is moved to a settlement account, the period is posted, and the amounts are kept together with the file for the Swedish Tax Agency.',
		notChosenTitle: 'The VAT period is not chosen',
		notChosen:
			'Choose in the settings how often the company reports VAT and from which day it is reported here.',
		notChosenAsk: 'An administrator chooses in the settings how often the company reports VAT.',
		noVatTitle: 'The company does not report VAT',
		noVat: 'That is chosen in the settings.',
		toSettings: 'To the settings',
		suggestionsWaiting: (count: number) =>
			count === 1
				? '1 account has another VAT box than the one suggested, or none.'
				: `${count} accounts have another VAT box than the one suggested, or none.`,
		seeSuggestions: 'Look at the suggestions',
		caption: 'VAT periods, the latest first',
		period: 'Period',
		due: 'Due',
		dueWithTaxReturn: 'Goes with the income tax return',
		dueHelp:
			'If the day is a holiday or a Saturday, the next working day applies; that is not taken into account. For yearly VAT the day depends on the form of the company.',
		state: 'Status',
		states: {
			open: 'Not reported',
			reported: 'Reported',
			changed: 'Changed since it was reported'
		},
		running: 'Running',
		toPay: 'To pay',
		toPayHelp: 'The amounts count preliminary vouchers. Minus is VAT to be refunded.',
		empty: 'No VAT periods yet.',
		backToList: 'To the VAT periods',
		reportTitle: (period: string) => `VAT ${period}`,
		reportCaption: (period: string) => `VAT report for ${period}`,
		days: 'The period',
		box: 'Box',
		item: 'Line of the return',
		amount: 'In the books',
		declared: 'Declared',
		declaredHelp: 'whole kronor',
		allBoxes: 'Show empty boxes',
		sections: {
			sales: 'Taxable sales or withdrawals, VAT excluded',
			output: 'Output VAT on sales or withdrawals',
			purchases: 'Taxable purchases with reverse charge',
			'purchases-output': 'Output VAT on the purchases',
			exempt: 'Sales and the like that are exempt from VAT',
			import: 'Taxable amount of imports',
			'import-output': 'Output VAT on imports',
			input: 'Input VAT',
			total: 'VAT to pay or be refunded'
		},
		remarksTitle: 'To look over',
		stopsTitle: 'Keeps the period from being reported',
		remarkCount: (count: number) => `Number: ${count}.`,
		transfersTitle: 'Transfers that are not counted',
		transfersHelp:
			'They move the VAT to the settlement account and do not change what is declared.',
		movedTitle: 'Vouchers with another date',
		movedHelp: 'They belong to this period and are counted.',
		report: {
			title: 'Report the period',
			again: 'Report the period again',
			intro:
				'The VAT is moved to the settlement account, everything through the last day of the period is posted, and the amounts are kept. Nothing is sent to the Swedish Tax Agency.',
			changed:
				'The books say something else than what was reported. A correcting return replaces the last one as a whole.',
			notYet: (end: string) => `The period can be reported when it has ended, after ${end}.`,
			unchanged: 'The period has been reported, and the books have not changed since.',
			hindered: 'This has to be settled first:',
			open: 'Report …',
			confirmTitle: (period: string) => `Report the VAT for ${period}?`,
			confirmBody:
				'It cannot be undone. What is found to be wrong later is put right with a new return.',
			toPay: (amount: string) => `To pay: ${amount} kr`,
			toReceive: (amount: string) => `To be refunded: ${amount} kr`,
			nothing: 'No VAT to pay or be refunded.',
			posts: (count: number, end: string) =>
				count === 0
					? `The books are locked through ${end}.`
					: `${count === 1 ? '1 preliminary voucher is' : `${count} preliminary vouchers are`} posted, and the books are locked through ${end}.`,
			transfer: (date: string) => `The transfer of the VAT, dated ${date}`,
			noTransfer: 'There is no VAT to move.',
			notFiled:
				'Nothing is sent to the Swedish Tax Agency. The return is filed only when the file has been uploaded in the e-service Momsdeklaration and signed there.',
			confirm: 'Report',
			done: (period: string) => `The VAT for ${period} is reported in the books`,
			nextStep:
				'The return is not filed yet. Get the file, upload it in the e-service Momsdeklaration of the Swedish Tax Agency, and sign it there.',
			planChanged:
				'Something has been entered or changed since the report was shown. Here is the new one.'
		},
		returnsTitle: 'Reported',
		returnsCaption: 'VAT returns for the period',
		returnsHelp:
			'The program knows that a file was made, not that it was filed. The return is filed when the file has been uploaded and signed at the Swedish Tax Agency.',
		returnNumber: 'No.',
		madeAt: 'Reported',
		madeBy: 'By',
		voucher: 'Transfer',
		openTransfer: (number: number) => `Transfer for return ${number}`,
		file: 'File',
		getFile: 'Get the file',
		getFileOf: (number: number) => `Get the file of return ${number}`,
		replaced: 'replaced',
		draftFile: 'Get a draft of the file',
		howToUpload: 'How to upload the file (skatteverket.se, in Swedish)',
		next: 'VAT',
		nextOpen: (period: string, due: string) => (due ? `${period}, due ${due}` : period),
		belongsTo: 'Belongs to the VAT period',
		belongsToDate: 'The one that the date is in',
		belongsToHelp:
			'For what belongs to a period that has been reported already. The period is then shown as changed and is reported again.',
		movesVatOf: 'Moves the VAT for',
		suggestions: {
			title: 'VAT boxes of the accounts',
			intro: (source: string) =>
				`The suggestions go by the account numbers of ${source}. Nothing is changed until you accept it. See that the accounts are used as their names say.`,
			caption: 'Accounts where the suggestion differs from what the account has',
			choose: 'Choose',
			chooseOne: (account: string) => `Choose ${account}`,
			chooseAll: 'Choose all',
			current: 'Has now',
			none: 'none',
			suggested: 'Suggested',
			accept: (count: number) =>
				count === 1 ? 'Accept 1 suggestion' : `Accept ${count} suggestions`,
			accepted: (count: number) =>
				count === 1 ? '1 account got its VAT box.' : `${count} accounts got their VAT boxes.`,
			changed:
				'The chart of accounts has changed meanwhile. Here are the suggestions as they are now.',
			nothing: 'The accounts already have the VAT boxes that are suggested.',
			leftOutTitle: 'Accounts without a suggestion',
			leftOutHelp: 'They have to do with VAT or sales but get no box by themselves.',
			backToAccounts: 'To the chart of accounts'
		}
	},
	sru: {
		title: 'Tax return',
		intro:
			'The rows of the income tax return that come from the books are worked out from the reporting codes of the accounts, fiscal year by fiscal year. The files that are made here hold those rows and are uploaded to the Swedish Tax Agency. The rest of the return is not made here, and it is signed at the agency.',
		noFormTitle: 'Nobody has said what kind of company it is',
		noForm: 'Choose in the settings whether the company is a limited company or a sole trader.',
		noFormAsk:
			'An administrator chooses in the settings whether the company is a limited company or a sole trader.',
		suggestedForm: (form: string) =>
			`The organisation number and the chart of accounts point to: ${form.toLowerCase()}.`,
		toSettings: 'To the settings',
		suggestionsWaiting: (count: number) =>
			count === 1
				? '1 account has another reporting code than the one suggested, or none.'
				: `${count} accounts have another reporting code than the one suggested, or none.`,
		seeSuggestions: 'Look at the suggestions',
		caption: 'Fiscal years, the latest first',
		year: 'Fiscal year',
		form: 'Form',
		forms: {
			INK2R: 'INK2R, the balance sheet and income statement of a limited company',
			NE: 'NE, the balance sheet and income statement of a sole trader'
		},
		period: 'Period of taxation',
		state: 'State',
		states: {
			open: 'No files made',
			filed: 'Files made',
			changed: 'Changed since the files',
			none: 'No form'
		},
		running: 'Running',
		filedAt: 'Files made',
		listHelp:
			'The program knows that files have been made, not that they have been handed in. The return is filed when it has been signed at the Swedish Tax Agency.',
		empty: 'No fiscal years have been set up yet.',
		backToList: 'To the tax return',
		statementTitle: (days: string) => `Tax form rows ${days}`,
		result: 'Result of the year',
		rowsCaption: (days: string) => `The fields of the form for ${days}`,
		allFields: 'Show empty fields',
		noRows: 'No account with a reporting code has an amount this year.',
		field: 'Field',
		row: 'Row',
		item: 'Row of the form',
		amount: 'According to the books',
		filed: 'Declared',
		filedHelp: 'whole kronor',
		parts: {
			assets: 'Assets',
			'equity-liabilities': 'Equity and liabilities',
			result: 'Result',
			year: 'Result of the year'
		},
		resultAdded: (amount: string) =>
			`Includes the result of the year, which has not been moved to an account: ${amount}`,
		rowsHelp: (block: string) =>
			`The fields are those of the Swedish Tax Agency for ${block}. Amounts are filed in whole kronor, with the öre dropped. A field that the form prints with a minus is filed as a positive amount.`,
		notesTitle: 'To look over',
		stopsTitle: 'Stops the files',
		findingFields: (fields: string) => `Fields: ${fields}.`,
		findingAccounts: (accounts: string) => `Accounts: ${accounts}.`,
		make: {
			title: 'Make the files',
			again: 'Make the files again',
			intro:
				'The files INFO.SRU and BLANKETTER.SRU are made of what is shown here, and what they say is kept with its history. Nothing is sent to the Swedish Tax Agency.',
			changed:
				'The books say something else than the last files. New files replace the former ones as a whole.',
			unchanged: 'The files have been made and the books have not changed since.',
			open: 'Make the files …',
			notAllowed: 'An administrator or an accountant makes the files.',
			confirmTitle: (days: string) => `Make the files for ${days}?`,
			confirmBody:
				'What the files say is kept and cannot be removed. If the books change later, new files are made.',
			block: 'Block of the form',
			withNotes: (count: number) =>
				count === 1
					? 'There is 1 thing to look over. It does not stop the files.'
					: `There are ${count} things to look over. They do not stop the files.`,
			notSent:
				'Nothing is sent to the Swedish Tax Agency. The return is filed only when it has been signed there.',
			confirm: 'Make the files',
			done: (number: number) => `The files have been made (no. ${number})`,
			nextStep: {
				INK2R:
					'The return has not been filed yet. The files hold only the balance sheet and the income statement (INK2R). The main form (INK2) and the tax adjustments (INK2S), which a limited company files as well, are not made here. It has not been tried that the Swedish Tax Agency takes the balance sheet and the income statement by themselves: ask the agency how the rest is filed before the files are uploaded in its file transfer service. The return is signed at the agency.',
				NE: 'The return has not been filed yet. The files hold the balance sheet and the income statement of the NE appendix. Get both files and read them into the income tax return service of the Swedish Tax Agency, where the rest is filled in and the return is signed.'
			},
			changedMeanwhile:
				'Something was entered or changed since the rows were shown. Here they are as they are now.'
		},
		filingsTitle: 'Files made',
		filingsCaption: 'Files that have been made of the fiscal year',
		filingsHelp:
			'The last files are the ones that hold. Earlier ones are kept to show what was made then.',
		filingNumber: 'No.',
		madeAt: 'Made',
		madeBy: 'By',
		files: 'Files',
		replaced: 'replaced',
		getFileOf: (name: string, number: number) => `Get ${name} of the files no. ${number}`,
		suggestions: {
			title: 'Reporting codes of the accounts',
			intro: (form: string) =>
				`The codes are fields of ${form}, and the suggestions follow the account numbers. Nothing is changed before you have accepted it. See that the accounts are used as their names say.`,
			caption: 'Accounts where the suggestion differs from what the account has',
			none: 'none',
			review: 'To review',
			reviewHelp: (count: number) =>
				count === 1
					? '1 account is marked To review: its number alone does not settle where it belongs. It is not chosen beforehand.'
					: `${count} accounts are marked To review: their numbers alone do not settle where they belong. They are not chosen beforehand.`,
			accepted: (count: number) =>
				count === 1
					? '1 account got its reporting code.'
					: `${count} accounts got their reporting codes.`,
			changed:
				'The chart of accounts was changed meanwhile. Here are the suggestions as they are now.',
			nothing: 'The accounts already have the reporting codes that are suggested.'
		}
	},
	chartEdition: {
		title: 'Update the chart of accounts',
		intro:
			'The accounts of the company are held against a newer chart of accounts, account by account on the number. What would change is shown first. Nothing is changed until you have looked at it and chosen.',
		noRight: 'The chart of accounts is updated by an administrator or an accountant.',
		backToAccounts: 'To the chart of accounts',
		template: 'Chart of accounts to change to',
		current: (title: string) => `The company now has: ${title}.`,
		day: 'In force from',
		dayNext: (day: string) => `The first day of the next fiscal year, ${day}`,
		dayCurrent: (day: string) => `The first day of this fiscal year, ${day}`,
		dayHelp:
			'The change is in force from the first day of a fiscal year. Earlier years keep the names of their accounts and the layout of their reports.',
		show: 'Show what would change',
		reading: 'The charts are being compared …',
		planTitle: (title: string, day: string) => `${title} from ${day}`,
		nothing: 'The company has this chart of accounts already. There is nothing to change.',
		fromUnknown:
			"The program does not know the chart of accounts that the company has now. No account can therefore be said to be taken away: those that are not in the new chart count as the company's own.",
		layout:
			'The balance report and the result report get the layout of the new chart from that day.',
		showAccounts: (count: number) =>
			count === 1 ? 'Show the account' : `Show the ${count} accounts`,
		account: 'Account',
		added: {
			title: 'New accounts',
			count: (count: number) =>
				count === 1 ? '1 account is added.' : `${count} accounts are added.`,
			caption: 'Accounts that are added'
		},
		names: {
			title: 'Other names',
			intro:
				'An account that is chosen gets the name of the chart from the day of the change. Earlier years show the name that was in force then. Clear the mark of the accounts that are to keep their names.',
			caption: 'Accounts that have another name in the chart',
			choose: 'Choose',
			chooseAll: 'Take every new name',
			chooseOne: (account: string) => `Take the new name of ${account}`,
			oldName: 'Name now',
			newName: 'Name in the chart',
			chosen: (chosen: number, total: number) => `${chosen} of ${total} names are changed.`,
			numbered: (count: number) =>
				count === 1
					? 'Take away the number at the beginning of the name of 1 account'
					: `Take away the number at the beginning of the names of ${count} accounts`,
			numberedHelp:
				'In older charts every name begins with the number of the account. The rest of the name is the same.'
		},
		places: {
			title: 'Another heading',
			count: (count: number) =>
				count === 1
					? '1 account is moved to the heading it has in the new chart.'
					: `${count} accounts are moved to the headings they have in the new chart.`
		},
		types: {
			title: 'Another type of account',
			changed: (count: number) =>
				count === 1
					? '1 account without vouchers changes its type.'
					: `${count} accounts without vouchers change their type.`,
			kept: 'Accounts with vouchers keep their type, even if they have another in the new chart.',
			caption: 'Accounts that have another type in the chart',
			oldType: 'Type now',
			newType: 'Type in the chart',
			changes: 'Changed',
			stays: 'Kept'
		},
		gone: {
			title: 'Accounts that are no longer there',
			usedIntro:
				'Accounts with vouchers are kept and marked as no longer in the chart from the day of the change. Such an account can be given an account in its place. That one is then shown on the account, and what stands on an account of the balance sheet is moved to it by a voucher on the day of the change.',
			caption: 'Accounts with vouchers that are not in the new chart',
			balance: 'Balance the day before',
			replacement: 'Replaced by',
			replacementFor: (account: string) => `Replacement for ${account}`,
			replacementPlaceholder: 'Account number',
			suggested: (account: string) => `Suggested: ${account}`,
			use: 'Use the suggestion',
			useFor: (account: string) => `Use the suggestion for ${account}`,
			look: 'To be looked at',
			because: {
				'same-name': 'The account with the same name.',
				moved: 'The account has moved to another number.',
				narrower: 'The new chart splits the account. This is the nearest one.'
			},
			hindrances: {
				unknown: 'There is no such account after the change, or it is a heading.',
				itself: 'The account cannot take its own place.',
				posted:
					'The day of the change is posted already, so the balance cannot be moved. Leave the field empty and move the balance by hand on a later day.'
			},
			notMovable:
				'The day of the change is posted already. An account that something stands on can therefore not be given a replacement here: its balance is then moved by hand on a later day.',
			unused: (count: number) =>
				count === 1
					? '1 account without vouchers is hidden.'
					: `${count} accounts without vouchers are hidden.`,
			unusedCaption: 'Accounts without vouchers that are hidden'
		},
		back: {
			title: 'Accounts that are in the chart again',
			intro:
				'An earlier change marked them as no longer there. The mark is taken away. An account that is hidden stays hidden.'
		},
		own: {
			title: "The company's own accounts",
			intro: (count: number) =>
				count === 1
					? '1 account is in neither chart. It is left as it is.'
					: `${count} accounts are in neither chart. They are left as they are.`,
			hide: (count: number) =>
				count === 1
					? "Hide the account of the company's own that has no vouchers"
					: `Hide the ${count} accounts of the company's own that have no vouchers`,
			caption: "The company's own accounts"
		},
		look: {
			title: 'To look over afterwards',
			intro:
				'These point at accounts that are no longer in the chart. Nothing is changed in them by the change.',
			caption: 'What points at accounts that are no longer there',
			what: 'What',
			kinds: {
				'voucher-template': 'Voucher template',
				setting: 'Setting for VAT',
				'invoice-setting': 'Setting for invoices',
				article: 'Article',
				customer: 'Customer',
				supplier: 'Supplier',
				'bank-account': 'Bank account'
			}
		},
		change: 'Update the chart of accounts',
		changing: 'The chart of accounts is being updated …',
		fixFirst: 'Put right the replacements that are marked above first.',
		confirmTitle: 'Update the chart of accounts?',
		confirmBody: (title: string, day: string) =>
			`The company gets the chart ${title} from ${day}. A change cannot be undone, but it can be followed by another one from a later year.`,
		changed: 'Something has changed in the meantime. Here are the changes as they would be now.',
		done: {
			title: 'The chart of accounts is updated',
			summary: (title: string, day: string) => `The company has the chart ${title} from ${day}.`,
			added: (count: number) => `New accounts: ${count}`,
			renamed: (count: number) => `New names: ${count}`,
			moved: (count: number) => `Moved to another heading: ${count}`,
			retyped: (count: number) => `New type of account: ${count}`,
			hidden: (count: number) => `Hidden: ${count}`,
			left: (count: number) => `Marked as no longer in the chart: ${count}`,
			back: (count: number) => `In the chart again: ${count}`,
			voucher:
				'The balances were moved by a voucher, which is preliminary until the period is posted.',
			toVoucher: 'Show the voucher',
			toAccounts: 'Show the chart of accounts',
			next: 'Have a look at the suggestions for VAT boxes and reporting codes: accounts that the company had already keep theirs.'
		}
	},
	bank: {
		title: 'Bank',
		intro:
			'Read in statements from the bank, hold their lines against the books and enter what is missing. Nothing is entered until somebody has accepted it.',
		noAccounts: 'There is no bank account yet.',
		noAccountsHelp:
			'Add a bank account and say which account of the books it is. Statements can be read in after that.',
		addAccount: 'New bank account',
		editAccount: 'Change the bank account',
		account: 'Bank account',
		readIn: 'Read in a statement',
		reconcile: 'Reconciliation',
		toDo: (count: number) => (count === 1 ? '1 line to do' : `${count} lines to do`),
		through: (date: string, balance: string) =>
			balance ? `read in through ${date}, balance ${balance}` : `read in through ${date}`,
		nothingRead: 'No statement has been read in for the account.',
		show: 'Show',
		states: { todo: 'To do', done: 'Done', struck: 'Struck out' },
		allStates: 'All',
		search: 'Search in text, counterparty and reference',
		lines: (count: string) => `Lines (${count})`,
		empty: 'No lines to do. Read in a statement to get more.',
		noMatch: 'No lines match.',
		day: 'Day',
		amount: 'Amount',
		text: 'Text',
		state: 'State',
		balance: 'Balance after',
		counterparty: 'Counterparty',
		reference: 'Reference',
		left: 'Left to do',
		ofStatement: (row: number) => `Row ${row} of the file`,
		choosePrompt: 'Choose a line in the list.',
		acceptAll: (count: number) =>
			count === 1 ? 'Accept 1 certain suggestion' : `Accept ${count} certain suggestions`,
		acceptAllHelp:
			'A suggestion is certain when the line can hardly be anything else: a voucher with the same amount near the day, an invoice that the line names, or a line that has always been entered in the same way.',
		acceptedAll: (done: number) => (done === 1 ? '1 line is done.' : `${done} lines are done.`),
		acceptedSome: (done: number, failed: number) =>
			`${done} lines are done. ${failed} suggestions could not be accepted; they are still there.`,
		accepting: 'Accepting …',
		doneHeading: 'This is what the line is in the books',
		how: {
			voucher: 'Held against a voucher',
			entered: 'Entered from the line',
			payment: 'Payment of invoices',
			struck: 'Struck out'
		},
		unposted: 'preliminary',
		takeBack: 'Take back',
		takeBackOf: (what: string) => `Take back: ${what}`,
		takeBackHelp: 'The voucher or the payment stays in the books when something is taken back.',
		tookBack: 'Taken back. The line is to do again.',
		suggestions: 'Suggestions',
		noSuggestions: 'No suggestion for this line.',
		accept: 'Accept',
		acceptOf: (what: string) => `Accept: ${what}`,
		accepted: 'The line is done.',
		certain: 'Certain',
		kinds: {
			voucher: 'A voucher that is there',
			invoice: 'Payment of a customer invoice',
			'supplier-invoice': 'Payment of a supplier invoice',
			transfer: 'Transfer between own accounts',
			history: 'As before'
		},
		transferWith: (account: string) => `The other line is on ${account}.`,
		history: (times: number, of: number) =>
			of === 1
				? 'One line with the same text has been entered like this.'
				: `Lines with the same text have been entered like this ${times} times out of ${of}.`,
		by: {
			reference: 'the reference is in the line',
			number: 'the invoice number is in the line',
			name: 'the name agrees',
			account: "the payee's account agrees",
			amount: 'the amount agrees'
		},
		rounding: (amount: string) => `Rounding ${amount}`,
		exchange: (amount: string) => `Exchange difference ${amount}`,
		open: (amount: string) => `unpaid ${amount}`,
		needsIssue: 'Payments of invoices are entered by those who may register payments.',
		ways: {
			enter: 'Enter',
			existing: 'A voucher that is there',
			invoices: 'Invoices',
			strike: 'Not to be entered'
		},
		waysLabel: 'What the line is',
		enterHelp:
			'The line on the bank account is filled in. Fill in the other account, or use the quick line or a template. The voucher is saved and held against the line in one step.',
		existingHelp:
			'Look up the voucher that the line is. What it puts on the bank account has to be the amount of the line.',
		invoicesHelp:
			'Choose the invoices that the payment is for. What is rounded off is worked out by the program.',
		invoiceSearch: 'Search for an invoice or a name',
		noOpenInvoices: 'No unpaid invoices match.',
		invoice: 'Invoice',
		party: 'Name',
		due: 'Due',
		openAmount: 'Unpaid',
		chooseInvoice: (number: string) => `Choose invoice ${number}`,
		chosenSum: (chosen: string, left: string) => `Chosen ${chosen} of the ${left} of the line`,
		enterPayment: 'Enter the payment',
		strikeHelp:
			'A line that is not to be entered, such as a correction by the bank that takes out another line, is struck out with a reason. It stays in the reconciliation as struck out.',
		reason: 'Reason',
		strike: 'Strike the line out',
		struck: 'The line is struck out.',
		invoiceSideLabel: 'Invoices of',
		invoiceSides: { customers: 'Customers', suppliers: 'Suppliers' },
		foreignLeftOut:
			'Invoices in another currency are not shown here. Register the payment on the invoice, and then hold the line against its voucher.',
		partAmount: (number: string) => `Amount for invoice ${number}`,
		finder: {
			find: 'Search for a voucher',
			standing: 'Vouchers with the amount of the line:',
			found: 'Vouchers that match:',
			choose: 'Hold against',
			chooseOf: (voucher: string) => `Hold against ${voucher}`
		},
		change: 'Change first',
		changeOf: (what: string) => `Change first: ${what}`,
		more: 'Show more lines',
		lineHeading: 'The line',
		part: 'Made up of',
		entryLines: 'Entry',
		hasSuggestion: 'Suggestion',
		accountOf: (number: string, name: string) => `Entered on ${number} ${name}`,
		hiddenAccount: 'hidden',
		accountDialog: {
			newTitle: 'New bank account',
			editTitle: 'Change bank account',
			description: 'An account at a bank, and which account of the books it is.',
			name: 'Name',
			nameHelp: 'For example Business account.',
			bookAccount: 'Account of the books',
			bookAccountHelp:
				'The account that the bank account is entered on, for example 1930. It cannot be another one once statements have been read in.',
			noAccount: 'No account matches.',
			accountMissing: 'Choose an account of the books.',
			bankName: 'Bank',
			number: 'Account number or IBAN',
			numberHelp: 'Used to know the account in the files of the bank.',
			hidden: 'Hide the bank account',
			saved: 'The bank account is saved.',
			remove: 'Remove',
			removed: 'The bank account is removed.'
		},
		import: {
			title: 'Read in a statement',
			intro:
				'Choose the file that you fetched in the internet bank (CSV, Excel or ISO 20022), or paste the rows. You see what would be read in before anything is kept, and nothing is entered in the books by reading it in.',
			choose: 'Choose a file',
			chooseOther: 'Choose another file',
			dropHelp: 'or drop the file anywhere on the page.',
			dropNow: 'Drop the file to read it.',
			paste: 'Paste rows',
			pasteHelp: 'Mark the rows in the internet bank, copy them and paste them here.',
			pasteLook: 'Look at the rows',
			pastedName: 'pasted.txt',
			checking: 'Reading the file …',
			file: 'File',
			kind: 'Kind',
			kinds: {
				table: 'Table (CSV or pasted rows)',
				workbook: 'Excel',
				camt: 'ISO 20022 (camt)',
				unknown: 'Unknown'
			},
			bank: 'Bank',
			accountInFile: 'Account according to the file',
			period: 'Period',
			periodValue: (from: string, to: string) => `${from} to ${to}`,
			opening: 'Balance before',
			closing: 'Balance after',
			linesLabel: 'Lines',
			linesValue: (lines: number, fresh: number, known: number) =>
				`${lines} in the file, ${fresh} new, ${known} are there already`,
			moneyIn: 'In',
			moneyOut: 'Out',
			stops: 'This keeps the file from being read in',
			confirm: 'This you have to confirm',
			remarks: 'Good to know',
			row: (row: number) => `row ${row}`,
			rowHeading: 'Row',
			noAnswer:
				'The server did not answer. The statement may have been read in all the same: try again, and it is not read in twice.',
			moreFindings: (count: number) => `And ${count} more.`,
			columns: 'Which column is which?',
			columnsHelp:
				'Choose for each column what it holds. The choice is kept on the bank account until next time.',
			column: (number: number) => `Column ${number}`,
			roles: {
				'': 'Not used',
				date: 'Day',
				text: 'Text',
				amount: 'Amount',
				paid_in: 'Paid in',
				paid_out: 'Paid out',
				balance: 'Balance',
				counterparty: 'Counterparty',
				reference: 'Reference',
				value_date: 'Value date',
				bank_id: "The bank's id"
			},
			missing: {
				date: 'Point out the column with the day.',
				amount: 'Point out the column with the amount, or those with what was paid in and out.'
			},
			lookAgain: 'Read again with these columns',
			firstLines: 'The new lines',
			firstLinesMore: (shown: number, all: number) => `The first ${shown} of ${all} are shown.`,
			confirmBox: 'I have seen what is to be confirmed, and it is right.',
			readIn: (count: number) => (count === 1 ? 'Read in 1 line' : `Read in ${count} lines`),
			reading: 'Reading in …',
			done: (count: number, number: number) =>
				count === 1
					? `1 line is read in (statement ${number}).`
					: `${count} lines are read in (statement ${number}).`,
			toLines: 'To the lines',
			changed:
				'Something has changed since the file was looked at, so it has been read again. Look it over once more.',
			statements: 'Statements that are read in',
			noStatements: 'No statement has been read in for the account.',
			number: 'No.',
			readAt: 'Read in',
			known: 'There already',
			findings: {
				'bank.not-a-statement':
					'The file is no statement that can be read: neither a table, an Excel file nor ISO 20022.',
				'bank.is-pdf':
					'The file is a PDF. Fetch the statement as CSV or Excel in the internet bank.',
				'bank.old-workbook':
					'The file is an Excel file of the old kind (.xls). Save it as .xlsx or CSV.',
				'bank.too-large': 'The file is too large.',
				'bank.damaged': 'The file is damaged or cut off.',
				'bank.unsupported': 'The file is of a kind that is not read.',
				'bank.layout-unknown': 'It cannot be told which column is which. Point them out below.',
				'bank.no-lines': 'The file holds no transactions.',
				'bank.layout-guessed':
					'The columns were told from what they hold, as the file has no known headings. Check below that they are right.',
				'bank.row-unreadable': (detail: string) =>
					`A row has a day or an amount that cannot be read: ${detail}`,
				'bank.amount-rounded': (detail: string) =>
					`An amount has more than two decimals and has been rounded: ${detail}`,
				'bank.balance-broken': (detail: string) =>
					`The balance does not follow from the lines. The difference is ${detail}.`,
				'bank.amount-in-other-currency': (detail: string) =>
					`An entry is in another currency than the account: ${detail}`,
				'bank.format-untried':
					'The format has not been tried with a file from the bank itself. Look the lines over with extra care.',
				'bank.rows-skipped': (detail: string) =>
					`Rows without a transaction have been skipped: ${detail}.`,
				'bank.dates-out-of-order':
					'The lines were not in the order of their days and have been sorted.',
				'bank.several-accounts': 'The file holds several accounts.',
				'bank.entry-not-booked': (detail: string) =>
					`An entry is not booked at the bank (status ${detail}).`,
				'bank.parts-differ': 'The parts of an entry do not come to the entry.',
				'bank.account-unclear':
					'The file holds several accounts, and none of them is known as this bank account.',
				'bank.wrong-account': (detail: string) =>
					`The file belongs to another of the company's bank accounts: ${detail}`,
				'bank.other-currency': (detail: string) =>
					`The file is in another currency than that of the company: ${detail}`,
				'bank.nothing-new': 'All the lines of the file are read in already.',
				'bank.account-differs': (detail: string) =>
					`The file names an account that is not known as this bank account: ${detail}`,
				'bank.new-in-read-period': (detail: string) =>
					`New lines are on days that an earlier statement covered: ${detail}.`,
				'bank.gap': (detail: string) =>
					`The balance before the first new line is not the balance after the last one that was read in: a statement may be missing in between. The difference is ${detail}.`,
				'bank.known-lines': (detail: string) =>
					`Lines that are read in already are skipped: ${detail}.`
			}
		},
		reconciliation: {
			title: 'Bank reconciliation',
			intro:
				'The balance of the bank against that of the books on a day, and what explains the difference.',
			date: 'Day',
			dateHelp: 'Empty: the day of the last line that was read in.',
			atBank: (date: string) => `Balance according to the bank ${date}`,
			inBooks: (date: string) => `Balance according to the books ${date}`,
			difference: 'Difference (the books less the bank)',
			noBank: 'No statement that says the balance of the bank has been read in for this day.',
			agrees: 'The bank and the books agree.',
			explained: 'The difference is explained by',
			beforeFirst: (date: string) => `Difference before the first line that was read in ${date}`,
			booksOnly: 'In the books but not at the bank',
			bankOnly: 'At the bank but not in the books',
			lines: (count: number) => (count === 1 ? '1 line' : `${count} lines`),
			vouchers: (count: number) => (count === 1 ? '1 voucher' : `${count} vouchers`),
			unread: 'Movements at the bank that are not read in',
			unexplained: 'Unexplained',
			states: { todo: 'To do', struck: 'Struck out', later: 'Entered later' },
			atBankLater: 'At the bank later',
			voucher: 'Voucher',
			sum: 'Sum',
			cut: (shown: number, all: number) =>
				`The first ${shown} of ${all} are shown. The PDF has all.`
		}
	},
	systemDocumentation: {
		title: 'System documentation',
		intro:
			'The description of how the company’s books are kept, which the Swedish Bookkeeping Act requires. The program writes it out of what the books hold, and keeps a version when vouchers are posted for the first time and when a fiscal year is closed.',
		show: 'Show',
		asNow: 'As it is now',
		versionOption: (number: number, when: string, reason: string) =>
			`Version ${number}, ${when} (${reason})`,
		reasons: {
			posting: 'when vouchers were posted',
			'year-closed': 'when a fiscal year was closed',
			request: 'on request'
		},
		state: {
			none: 'No version has been kept yet. The program keeps one when vouchers are posted for the first time.',
			same: (number: number, when: string) =>
				`This is what was kept as version ${number} on ${when}.`,
			changed: (number: number, when: string) =>
				`The documentation has changed since version ${number} was kept on ${when}.`,
			version: (number: number, when: string, by: string, reason: string) =>
				`Version ${number}, kept ${when}${by ? ` by ${by}` : ''} ${reason}. A version that is kept does not change.`
		},
		keep: 'Keep as a new version',
		kept: (number: number) => `Kept as version ${number}.`,
		showNow: 'Show it as it is now',
		noVersion: 'There is no such version.',
		contents: 'Contents',
		tableOf: (section: string) => `Table in the section ${section}`,
		notes: {
			title: 'The company’s own words',
			intro:
				'What the program cannot know: who keeps the books, where backups and papers are kept, and which other systems hand information to the books. The text is shown in the documentation, at the place named under each field.',
			where: (section: string) => `Shown in section ${section}.`,
			left: (count: number) => (count === 1 ? '1 character left' : `${count} characters left`),
			tooLong: (over: number) =>
				over === 1
					? 'The text is 1 character too long.'
					: `The text is ${over} characters too long.`,
			save: 'Save the words',
			saved: 'The words are saved.',
			reset: 'Reset',
			unsaved: 'There are changes that are not saved.',
			readOnly: 'These are changed by an administrator or an accountant.',
			conflict: 'Somebody else has changed them meanwhile. Read again and make the change again.'
		}
	},
	sieExport: {
		title: 'SIE export',
		intro:
			'Here you take out the books of a fiscal year as a SIE file, for the auditor, the accountant or another program. The file follows the SIE format, edition 4C. Nothing is changed in the books.',
		noYears: 'The company has no fiscal years set up yet.',
		year: 'Fiscal year',
		type: 'What the file is to hold',
		types: {
			'4': {
				name: 'Everything, with the vouchers (type 4)',
				holds: 'Chart of accounts, balances and all vouchers. Choose this to move the books.'
			},
			'1': {
				name: 'Balances of the year (type 1)',
				holds: 'Chart of accounts with opening and closing balances and the result of the year.'
			},
			'2': {
				name: 'Balances of the periods (type 2)',
				holds: 'As type 1, and the change month by month as well.'
			},
			'3': {
				name: 'Balances of objects (type 3)',
				holds: 'As type 2, and balances per cost centre, project and other objects as well.'
			}
		},
		preliminary: 'Include preliminary vouchers',
		toldTitle: 'This is what the file will hold',
		period: (start: string, end: string) => `The fiscal year ${start} – ${end}.`,
		previous: (start: string, end: string) =>
			`Balances of the year before, ${start} – ${end}, to compare with.`,
		accounts: (count: number) => (count === 1 ? '1 account.' : `${count} accounts.`),
		vouchers: (count: number) => (count === 1 ? '1 voucher.' : `${count} vouchers.`),
		voided: (count: number) =>
			count === 1
				? ' 1 of them is voided and written without rows, so that the number series is unbroken.'
				: ` ${count} of them are voided and written without rows, so that the number series is unbroken.`,
		preliminaryOut: (count: number) =>
			count === 1
				? '1 preliminary voucher in the year is left out.'
				: `${count} preliminary vouchers in the year are left out.`,
		preliminaryIn: (count: number) =>
			count === 1
				? '1 preliminary voucher is included, without a number.'
				: `${count} preliminary vouchers are included, without numbers.`,
		objects: (count: number) => (count === 1 ? '1 object.' : `${count} objects.`),
		replacedTitle: 'Some characters cannot be written in a SIE file',
		replaced: (count: number) =>
			count === 1
				? '1 character is not in the character set of the SIE format and is written as a question mark.'
				: `${count} characters are not in the character set of the SIE format and are written as question marks.`,
		remarks: {
			'sie-export.opening-not-zero': {
				title: 'The opening balances do not come to zero',
				text: (amount: string) =>
					`The difference is ${amount}. Most often the result of an earlier year has not been moved to equity. Another program may refuse to read the file.`
			},
			'sie-export.year-open': {
				title: 'The fiscal year is not closed',
				text: () =>
					'The file shows the books as they are now. They can change until the year is closed.'
			}
		},
		get: 'Get the file',
		help: 'SIE files end in .se and are written in the character set that the format asks for. They therefore look odd when opened in a text editor.',
		toImport: 'To the SIE import'
	},
	sie: {
		title: 'SIE import',
		intro:
			'Read in books from another program, or vouchers from a payroll program for example. SIE types 1–4 of format 4C can be read. The file is checked first, and nothing changes until you choose to import it.',
		choose: 'Choose SIE files',
		chooseOther: 'Choose other files',
		dropHelp:
			'Or drop the files anywhere on the page. A SIE file usually ends with .se or .si. If there are several fiscal years, choose all of the files at once.',
		dropNow: 'Drop the files here',
		tooLarge: (size: string) => `The file is too large. At most ${size}.`,
		checking: 'Checking the file …',
		reviewTitle: (name: string) => `Check of ${name}`,
		into: (company: string, hasVouchers: boolean) =>
			hasVouchers
				? `The import goes into ${company}, which has vouchers already.`
				: `The import goes into ${company}, which has no vouchers yet.`,
		useNumber: (number: string) => `Use the organisation number ${number}`,
		numberMissing:
			'The company here has no organisation number. You can take the one in the file, and the next file is then checked against it.',
		numberSet: 'The organisation number is saved.',
		moreYears: (start: string, end: string) =>
			`The file is for the fiscal year ${start} – ${end}. Later years are read in with more files. Each file is checked against the year before.`,
		queue: {
			title: 'Files to import',
			help: 'The files are checked and imported one at a time, the oldest year first. Your choices follow along to the next file.',
			file: 'File',
			year: 'Fiscal year',
			state: 'State',
			noYear: 'Not said',
			states: { waiting: 'Waiting', current: 'Being checked', done: 'Imported' },
			doneAs: (number: number) => `Imported as import ${number}`,
			reasons: {
				'other-company': 'Left out: the file has another organisation number.',
				'same-year': 'Left out: there is another file for the same fiscal year.',
				'year-missing': 'Left out: the fiscal year before is not among the files.',
				'too-large': 'Left out: the file is too large.',
				unreadable: 'Left out: the file cannot be read.'
			},
			none: 'None of the files can be imported. The list says why.',
			next: (name: string) => `Imported. Now ${name} is checked.`,
			allDone: (count: number) => `${count} files are imported`
		},
		verdict: {
			title: 'Balances',
			agrees: 'The balances agree with the file',
			agreesBody: (count: number) =>
				count === 1
					? 'The one account with a balance in the file gets the same balance here.'
					: `All ${count} accounts with a balance in the file get the same balance here: both closing balances and the result of the year.`,
			differs: (count: number) =>
				count === 1 ? '1 account differs from the file' : `${count} accounts differ from the file`,
			differsBody: (compared: number) =>
				`Of ${compared} accounts that were compared. The vouchers of the file come to other balances than the file says, and the books here get what the vouchers come to. Look at the accounts in the old program before you import.`,
			fromBalances: 'The balances are taken from the file',
			fromBalancesBody:
				'The file has no vouchers for the year, so the balances are read in as the file has them.',
			notInFile: 'The balances cannot be checked',
			notInFileBody:
				'The file has no closing balances. Compare the trial balance with the old program after the import.',
			differences: 'Accounts that differ',
			difference: 'Difference',
			moreDifferences: (count: number) => `${count} more accounts are not shown.`,
			opening: {
				agrees: 'The opening balances agree with what stands here.',
				differs: (count: number) =>
					count === 1
						? 'The opening balances differ from what stands here on 1 account.'
						: `The opening balances differ from what stands here on ${count} accounts.`,
				fromFile:
					'The opening balances are taken from the file. There is nothing here to compare them with.',
				notInFile: 'The file has no opening balances.'
			}
		},
		left: {
			title: 'What does not come along',
			all: 'Everything in the file is read in.',
			allElse: 'Everything else in the file is read in.',
			changed: (added: number, removed: number, program: string) =>
				`${added === 1 ? '1 row was added' : `${added} rows were added`} and ${removed === 1 ? '1 was removed' : `${removed} were removed`} in vouchers in ${program || 'the other program'} after they were entered. The books here get the vouchers as they became. The changes are still in the file, which is kept as a supporting document.`,
			what: {
				budget: (count: number) => `A budget (${count} amounts).`,
				'object-balances': (count: number) =>
					`Balances of objects, such as cost centres (${count} amounts).`,
				'object-periods': (count: number) => `Balances per period of objects (${count} amounts).`,
				quantities: (count: number) => `Quantities on the rows of vouchers (${count} rows).`
			},
			record: (record: string, count: number) =>
				count === 1
					? `The record ${record}, which is not in SIE types 1–4.`
					: `The record ${record}, which is not in SIE types 1–4 (${count} times).`
		},
		effects: {
			balances: 'affects balances',
			numbering: 'is about the numbering',
			none: 'does not affect the books'
		},
		findingCount: (count: number) => `(${count})`,
		getFindings: 'Download the remarks (CSV)',
		findingsFile: 'remarks',
		findingsHead: ['Weight', 'Effect', 'Remark', 'About', 'Line in the file', 'Code'],
		weights: { stops: 'Stops the import', confirm: 'To be confirmed', remark: 'Good to know' },
		file: {
			title: 'The file',
			program: 'Written by',
			written: 'Written on',
			type: 'SIE type',
			company: 'Company',
			organisationNumber: 'Organisation number'
		},
		plan: {
			title: 'What is read in',
			years: 'Fiscal years',
			vouchers: 'Vouchers',
			balanceVouchers: 'Vouchers for balances',
			balanceVouchersHelp:
				'Opening balances, and years that the file only has balances for, become vouchers in a series of their own.',
			balanceEntries: 'Vouchers for balances',
			balanceEntry: (rows: number, amount: string) =>
				rows === 1 ? `1 row, ${amount}` : `${rows} rows, ${amount}`,
			origins: {
				opening: 'Opening balances',
				year: 'Balances of the year',
				month: 'Balances of the month',
				result: 'The result of the year moved'
			},
			accounts: 'Accounts in the file',
			newAccounts: 'New accounts here',
			hiddenAccounts: (count: number) =>
				count === 1
					? 'of which 1 is not used in the file and is made hidden'
					: `of which ${count} are not used in the file and are made hidden`,
			shownAccounts: (count: number) =>
				count === 1
					? '1 hidden account is used in the file and is shown again.'
					: `${count} hidden accounts are used in the file and are shown again.`,
			hiddenHelp:
				'A hidden account is not offered when you choose an account. You show it again in the chart of accounts.',
			otherNames: (count: number) =>
				count === 1
					? '1 account has another name here and keeps it'
					: `${count} accounts have other names here and keep them`,
			otherNamesCaption: 'Accounts with other names',
			here: 'Here',
			inFile: 'In the file'
		},
		choices: {
			title: 'Choices',
			kind: 'What is the file?',
			reasons: {
				balances: 'Chosen because the file has balances, as only the books of a company have.',
				'no-balances': 'Chosen because the file has no balances, only vouchers.'
			},
			books: 'The books of the company',
			booksHelp:
				'For a move from another program. The vouchers are posted with the numbers they had.',
			vouchers: 'Vouchers from another system',
			vouchersHelp:
				'From a payroll program for example. The vouchers are preliminary and get numbers when they are posted.',
			encoding: 'Character set',
			encodingKnown: (encoding: string) => `Character set: ${encoding}. This is certain.`,
			encodings: {
				cp437: 'PC8 (CP437), as in SIE',
				'utf-8': 'UTF-8',
				'windows-1252': 'Windows-1252'
			},
			samples: 'The texts of the file are read as:',
			seriesCaption: 'Voucher series',
			seriesInFile: 'Series in the file',
			noSeries: '(without a name)',
			seriesHere: 'Series here',
			seriesHereFor: (series: string) => `Series here for ${series}`,
			count: 'Count',
			numbers: 'Numbers',
			gaps: (gaps: string) => `Not in the file: ${gaps}`,
			renumbered: 'Numbered anew. The old number is kept on the voucher.',
			numberedLater: 'Numbered when posted',
			newSeries: 'new',
			differenceAccount: (amount: string) =>
				`Account for the ${amount} that the opening balances lack`,
			differenceHelp:
				'Opening balances should come to zero. What they lack is usually the result of the year before, which has not been moved. It belongs to equity, account 2099 in a limited company.',
			lockDate: 'Lock the books through',
			lockDateHelp:
				'Nothing can be added or changed through that day. The lock cannot be lifted, since the Swedish Accounting Act requires that posted vouchers cannot be changed. Choose an earlier day if the year is not closed and you will go on with it here.',
			redate: (count: number, day: string) =>
				count === 1
					? `Date 1 voucher in a posted period ${day}`
					: `Date ${count} vouchers in a posted period ${day}`,
			redateHelp: 'The old date is written in the text of the voucher.',
			checkAgain: 'Check with the new choices'
		},
		stopsTitle: 'The file cannot be imported as it is',
		confirmTitle: 'This needs your decision',
		confirm: 'I have looked at this, and it is to be imported this way.',
		confirmFirst: 'Tick that you have looked at what is said above.',
		remarksTitle: 'Good to know',
		onLine: (line: number) => `line ${line}`,
		more: (count: number) =>
			count === 1 ? '1 more is not shown.' : `${count} more are not shown.`,
		import: 'Import',
		noUndo: 'The import cannot be undone.',
		noUndoTry:
			'If it was only a try, an administrator of the organisation can remove the whole company afterwards, under All companies.',
		changedFirst: 'You have changed the choices. Check the file again before you import it.',
		dialogTitle: 'Import the books?',
		dialogBody: (vouchers: number, date: string) =>
			`${vouchers === 1 ? '1 voucher is posted' : `${vouchers} vouchers are posted`}${date ? `, and the books are locked through ${date}` : ''}. This cannot be undone. If you are not sure, try it in a company of its own first.`,
		importing: 'Importing …',
		importingHelp:
			'It can take some minutes for a large company. Nobody else gets an answer from the company in the meantime. Keep the page open.',
		noAnswer:
			'The answer from the server did not arrive. The import may still have been made. Choose Import again: the same import is not made twice.',
		planChanged: 'The books have changed since the file was checked. Here is a new check.',
		done: (number: number) => `Import ${number} is done`,
		doneBooks: (vouchers: number, accounts: number) =>
			`${vouchers === 1 ? '1 voucher is posted' : `${vouchers} vouchers are posted`} and ${accounts === 1 ? '1 account was added' : `${accounts} accounts were added`}.`,
		doneVouchers: (vouchers: number) =>
			vouchers === 1
				? '1 preliminary voucher was entered.'
				: `${vouchers} preliminary vouchers were entered.`,
		next: {
			vouchers: 'See the vouchers',
			trialBalance: 'Compare the trial balance with the old program',
			check: 'Check the books',
			vatBoxes: 'Review the VAT boxes of the accounts',
			nextYear:
				'Are there more fiscal years? Choose their files above. Each file is checked against the year before.'
		},
		importsTitle: 'Imports that were made',
		importsCaption: 'SIE imports, the latest first',
		noImports: 'Nothing has been imported yet.',
		number: 'No.',
		time: 'Time',
		by: 'By',
		kind: 'Kind',
		kinds: { books: 'Books', vouchers: 'Vouchers' },
		year: 'Fiscal year',
		series: 'Series and numbers',
		getFile: (name: string) => `Download ${name}`,
		origin: {
			import: 'Imported',
			importNumber: (number: number) => `SIE import ${number}`,
			voucher: 'Number in the file',
			balances: 'balances in the file',
			entered: 'Entered there',
			enteredBy: 'Entered there by'
		},
		objects: 'Objects',
		startTitle: 'Getting started',
		start:
			'The company has no vouchers yet. If its books are in another program, you can move them here with a SIE file: chart of accounts, balances and vouchers. Otherwise you begin with a chart of accounts.',
		startImport: 'Import from SIE',
		startChart: 'Choose a chart of accounts',
		unknownFinding: 'Something that this client does not know of.',
		findings: {
			'sie.not-a-sie-file': 'The file is not a SIE file of type 1–4.',
			'sie.type-unknown': 'The SIE type cannot be read. It has to be 1–4.',
			'sie.cut-short': 'The file is cut short. Its end is missing.',
			'sie.checksum-wrong':
				'The checksum of the file is wrong. It may have been changed since it was written.',
			'sie.line-too-long': 'A line is too long to be right.',
			'sie.text-too-long': 'A text is too long to be right.',
			'sie.record-malformed': 'A line cannot be read.',
			'sie.row-outside-voucher': 'A line does not belong to any voucher.',
			'sie.date-invalid': 'A date cannot be read.',
			'sie.amount-invalid': 'An amount cannot be read.',
			'sie.amount-too-large': 'The amounts are larger than can be entered.',
			'sie.control-characters': 'The file has control characters. They are not read in.',
			'sie.quote-unclosed':
				'A quotation mark lacks its other half. The text is read to the end of the line.',
			'sie.object-list-odd': 'A list of objects has one without a number. It is not read in.',
			'sie.read-before': 'The file is marked as read into another program already (#FLAGGA 1).',
			'sie.budget-not-read': 'The budget in the file is not read in.',
			'sie.changed-rows':
				'Vouchers were changed in the other program. They are read in as they became. Lines that were added / removed:',
			'sie.unknown-record': 'A kind of line is not in SIE types 1–4 and is not read in.',
			'sie.year-unreadable': 'A fiscal year cannot be read.',
			'sie.account-twice': 'An account is in the file twice. The first name is used.',
			'sie.account-type-unknown':
				'The account type is unknown. It is taken from the account number instead.',
			'sie.currency-differs': 'The file is in another currency than the company.',
			'sie.organisation-differs': 'The file has another organisation number than the company here.',
			'sie.imported-before': 'This file has been imported already.',
			'sie.series-invalid':
				'A series code cannot be used. It has at most eight letters (A–Z) and digits.',
			'sie.series-taken-twice': 'Two series in the file cannot become the same series here.',
			'sie.series-not-here': 'The series is not here. Add it in the settings or choose another.',
			'sie.series-numbers-used': 'The series has vouchers with those numbers here already.',
			'sie.series-renamed': 'A series gets another code here.',
			'sie.series-renumbered':
				'The numbers of a series cannot be kept. The vouchers are numbered anew.',
			'sie.account-not-declared':
				'An account is used in the file but not described there, and is not here.',
			'sie.account-unknown':
				'The account for the difference is neither here nor in the chart of accounts.',
			'sie.account-is-heading': 'The account is a heading here and takes no entries.',
			'sie.account-in-other-currency': 'The account has another currency here.',
			'sie.reporting-code-not-read': 'A SRU code cannot be understood here and is not read in.',
			'sie.dimension-not-read':
				'A kind of object has a number that is not valid, and is not read in.',
			'sie.voucher-not-balanced': 'The voucher does not balance.',
			'sie.voucher-without-rows': 'The voucher has no lines and is not read in.',
			'sie.voucher-voided':
				'Vouchers without rows are read in as voided. The numbering is unbroken, and no balance changes.',
			'sie.date-in-posted-period': 'The voucher has a date in a posted period.',
			'sie.date-outside-year': 'The voucher has a date outside the fiscal year.',
			'sie.nothing-to-import': 'There is nothing to read in.',
			'sie.year-missing': 'The file does not say which fiscal year it is for.',
			'sie.year-too-long': 'The fiscal year is longer than 18 months or ends before it begins.',
			'sie.year-differs': 'The fiscal year has other dates here:',
			'sie.year-does-not-follow':
				'The fiscal year does not follow the last one here. It has to begin',
			'sie.year-has-vouchers':
				'There are vouchers in the fiscal year here already. A year can only be read in when it is empty.',
			'sie.year-before-not-read':
				'The year before is not read in, because the balances that the file has for it are not enough or do not lead to the opening balance of this year. The reports then lack figures to compare with.',
			'sie.balances-do-not-add-up': 'The balances of the file do not add up. The difference is',
			'sie.balance-of-result-account':
				'An income or expense account has a balance in the file. It is not read in.',
			'sie.result-of-balance-account':
				'A balance account has a result in the file. It is not read in.',
			'sie.opening-not-balanced':
				'The opening balances do not come to zero. The difference is put on an account:',
			'sie.opening-differs':
				'The opening balance in the file is not the closing balance here (the file / here). The balances here stand.',
			'sie.closing-differs':
				'The balances in the file are not what its vouchers come to. Accounts that differ:',
			'sie.voucher-not-ended':
				'A voucher begins before the one before it has ended. There is no telling which lines belong to which.',
			'sie.row-dates-differ':
				'Vouchers have lines with another date than their own. The lines get the date of the voucher. How many:',
			'sie.year-closed': 'The import posts in a fiscal year that is closed here:',
			'sie.later-vouchers':
				'There are vouchers here after the fiscal year already. Their opening balances change. The year ends',
			'sie.periods-differ':
				'The balances by month do not agree with those of the year. Those of the year are read in as one voucher.',
			'sie.result-moved':
				'The result of the year before is moved to equity, on the last day of that year:',
			'sie.result-row-missing':
				'The result of the year was moved without being on any result account in the file. It is read in on',
			'sie.lock-date-invalid':
				'The books cannot be posted through that day. Choose a day in the fiscal year, today at the latest.',
			'sie.preliminary-before-lock-date':
				'There are preliminary vouchers here through that day. Post or remove them first:'
		}
	},
	settings: {
		title: 'Settings',
		detailsTitle: 'The company',
		name: 'Name of the company',
		defaultSeries: 'Voucher series that is suggested',
		defaultSeriesHelp: 'The series a new voucher gets if no other is chosen.',
		deferral: 'Deferral rule',
		deferralMonth: 'By month',
		deferralQuarter: 'By quarter',
		deferralHelp:
			'Transactions other than cash may be posted up to 50 days after the end of the month, or of the quarter for those who may wait that long. The rule decides what counts as overdue.',
		legalForm: 'Kind of company',
		legalFormOther: 'Another, or not chosen',
		legalForms: {
			'limited-company': 'Limited company',
			'sole-trader': 'Sole trader'
		},
		legalFormHelp:
			'Settles which form the rows of the tax return are made for: INK2R for a limited company and NE for a sole trader.',
		layout: 'Layout of the reports',
		layoutDefault: 'The default (by account type)',
		layoutHelp:
			'The layout gives the headings of the balance report and the result report. It belongs to the chart of accounts.',
		vatTitle: 'VAT',
		vatPeriod: 'VAT is reported',
		vatPeriods: {
			none: 'Not at all',
			month: 'Every month',
			quarter: 'Every quarter',
			year: 'Once a fiscal year'
		},
		vatNotChosen: 'Not chosen',
		vatStart: 'From',
		vatStartHelp:
			'The first day of a month. What is dated earlier is reported elsewhere. Leave it empty for the fiscal year that is running.',
		vatAbove40Million: 'The taxable amount is above 40 million kronor a year',
		vatAbove40MillionHelp: 'The return is then due earlier.',
		vatSettlementAccount: 'Settlement account for VAT',
		vatRoundingAccount: 'Account for rounding',
		vatAccountDefault: (number: string) => `Leave it empty for account ${number}.`,
		saved: 'The settings are saved.',
		unsaved: 'There are changes that are not saved.',
		reset: 'Reset',
		changedElsewhere:
			'Someone else has changed the company in the meantime. Here it is as it is now; make the change again.',
		readOnly: 'These are changed by an administrator.',
		fixedTitle: 'Settled when the books were set up',
		fixedHelp: 'These cannot be changed in books that are begun.',
		language: 'Language',
		swedish: 'Swedish',
		english: 'English',
		chartTemplate: 'The chart of accounts was read from',
		seriesTitle: 'Voucher series',
		seriesHelp:
			'A series numbers its vouchers in an unbroken row. A series that has been added cannot be removed.',
		addSeries: 'Add a series',
		addSeriesBody: 'The code is at most eight letters and digits, for example B or LON.',
		code: 'Series',
		description: 'Description',
		numbering: 'Numbering',
		perYear: 'Starts again every fiscal year',
		continuous: 'Running without a break',
		isDefault: 'suggested',
		seriesAdded: (code: string) => `The series ${code} is added.`
	},
	fiscalYears: {
		title: 'Fiscal years',
		intro:
			'The vouchers are numbered by fiscal year. A year is laid up with its first and last day, and is closed when everything in it is posted.',
		caption: 'Fiscal years, the oldest first',
		none: (start: string) =>
			`No fiscal year is laid up yet. Until then the years are counted from the day the fiscal year begins (${start}).`,
		year: 'Year',
		first: 'First day',
		last: 'Last day',
		status: 'State',
		actions: 'Actions',
		open: 'Laid up',
		computed: 'Worked out',
		closed: 'Closed',
		closedBy: (who: string) => `by ${who}`,
		computedHelp:
			'A year that is worked out is not laid up: it follows from the day the fiscal year begins. Lay the year up to settle its last day.',
		add: 'Lay up a fiscal year',
		addBody:
			'The year is at most 18 months and begins the day after the last day of the year before.',
		layUp: 'Lay up',
		layUpYear: (key: string) => `Lay up the fiscal year ${key}`,
		change: 'Change the last day',
		changeYear: (key: string) => `Change the last day of the fiscal year ${key}`,
		changeBody:
			'The last day can be moved as long as the year is not closed and nothing is posted after the new day.',
		saved: (key: string, start: string, end: string) =>
			`The fiscal year ${key} is laid up: ${start} to ${end}.`,
		result: "The year's result",
		resultYear: (key: string) => `Voucher for the result of the year ${key}`,
		resultBody:
			"The year's result is worked out from the income and expense accounts and carried to equity with a voucher dated the last day of the year. It is not posted until the year is closed.",
		resultAccount: 'Result account (income or expense)',
		equityAccount: 'Equity account',
		resultText: (key: string) => `Result of the year ${key}`,
		accountMissing: 'Choose an account.',
		textMissing: 'Write a text.',
		enterResult: 'Enter the voucher',
		resultEntered: (key: string) => `The voucher for the result of the year ${key} is entered`,
		resultEnteredBody: 'It is not posted until the year is closed.',
		close: 'Close the year',
		closeYear: (key: string) => `Close the year ${key}`,
		closeTitle: (key: string) => `Close the fiscal year ${key}?`,
		closeBody: (end: string) =>
			`Everything through ${end} is posted and the year is closed. It cannot be undone, and nothing more can be entered in the year.`,
		closedNow: (key: string, posted: number) =>
			`The fiscal year ${key} is closed. ${posted === 1 ? '1 voucher was' : `${posted} vouchers were`} posted.`
	},
	history: {
		title: 'Processing history',
		intro:
			'What has been done to the books, in the order it was done, the latest first. The history is kept by the program and cannot be changed.',
		caption: 'Processing history, the latest first',
		number: 'No',
		time: 'Time',
		signature: 'Signature',
		kind: 'Event',
		text: 'Description',
		kinds: {
			start: 'The books were set up',
			import: 'SIE import',
			program: 'Program version',
			settings: 'Setting',
			account: 'Chart of accounts',
			'tax-table': 'Tax table',
			document: 'Document added',
			'document-removed': 'Document removed',
			'document-link': 'Document',
			register: 'Register',
			record: 'Record kept',
			'record-removed': 'Taken back',
			template: 'Voucher template',
			vat: 'VAT return',
			lock: 'Posting',
			correction: 'Correction',
			'fiscal-year': 'Fiscal year',
			check: 'Check'
		},
		shownAll: (count: number) => (count === 1 ? '1 event.' : `${count} events.`),
		shownSome: (count: number) => `The ${count} latest events are shown.`,
		more: 'Show more',
		checkTitle: 'Check of the books',
		checkIntro:
			'The check goes through that the voucher numbers are unbroken and that nothing posted, and nothing in the history, has been changed afterwards. What is found is written in the history.',
		check: 'Check the books',
		nothingFound: 'The check found nothing wrong',
		nothingFoundBody:
			'The voucher numbers are unbroken, and what is posted and the history are unchanged.',
		found: (count: number) =>
			count === 1 ? 'The check found 1 fault' : `The check found ${count} faults`,
		showVoucher: 'Show the voucher',
		where: (series: string, period: string, number: number) =>
			`(series ${series}${period ? ` ${period}` : ''}${number ? `, number ${number}` : ''})`,
		issues: {
			gap: 'A number is missing in the voucher series.',
			'duplicate-number': 'A number is there more than once in the voucher series.',
			changed: 'A posted voucher has been changed afterwards.',
			'head-mismatch': 'The latest voucher of the series is not the one that is noted.',
			'counter-mismatch': 'The counter of the series does not agree with the vouchers.',
			'unknown-series': 'A posted voucher belongs to a series that does not exist.',
			'missing-read-only': 'A posted voucher lacks its mark as read-only.',
			'posted-after-lock-date':
				'A voucher is posted though it is dated after the date the books are posted through.',
			'unposted-before-lock-date': 'A voucher in a posted period is not posted.',
			'correction-without-original': 'A correcting entry points at a voucher that does not exist.',
			'history-changed': 'The processing history has been changed afterwards.',
			'period-mismatch': 'A posted voucher is in the wrong period.',
			'document-changed': 'What is known of a document does not agree with the processing history.',
			'document-missing': 'A document that the processing history knows of is gone.',
			'document-link-broken': 'A link between a document and a voucher leads nowhere.',
			'document-file-missing': 'The file of a document is gone.',
			'document-file-changed': 'The file of a document has been changed or cut short.',
			'vat-return-changed':
				'A VAT return that was made is not what the processing history says it was.',
			'import-changed': 'A SIE import is not what the processing history says it was.',
			'record-changed':
				'What is kept of an invoice or a payment is not what the processing history says it was.',
			'record-gap': 'Numbers are missing in a series of invoices.',
			'record-voucher-broken': 'An invoice or a payment and its voucher do not agree.',
			unknown: 'A fault of a kind that this client does not know.'
		}
	},
	posting: {
		title: 'Post',
		intro:
			'When a period is posted, its vouchers get their numbers and can no longer be changed or removed. What has gone wrong is then put right with a correcting entry.',
		statusTitle: 'How it stands',
		overdue: 'Overdue',
		nothingOverdue: 'Nothing is waiting to be posted past its time limit.',
		overdueCount: (cash: number, other: number) =>
			(cash + other === 1
				? '1 voucher that is not posted is past its time limit'
				: `${cash + other} vouchers that are not posted are past their time limit`) +
			` (${cash} cash, ${other} other).`,
		overdueOldest: (date: string) => ` The oldest is dated ${date}.`,
		overdueHelp:
			'Cash payments are to be posted by the next working day, other transactions as soon as it can be done.',
		doTitle: 'Post a period',
		through: 'Post through',
		dateInvalid: 'Write a date.',
		showPlan: 'Show what is posted',
		refusedTitle: 'It cannot be posted through that date',
		planEmpty: (date: string) =>
			`There are no vouchers to post through ${date}. The period is locked all the same.`,
		planTotal: (count: number, date: string) =>
			count === 1
				? `1 voucher is posted through ${date} and gets this number:`
				: `${count} vouchers are posted through ${date} and get these numbers:`,
		planCaption: (date: string) => `What is posted through ${date}`,
		period: 'Period',
		count: 'Number',
		numbers: 'Numbers',
		post: (date: string) => `Post through ${date}`,
		confirmTitle: (date: string) => `Post through ${date}?`,
		confirmBody: (count: number) =>
			`${count === 1 ? '1 voucher is' : `${count} vouchers are`} posted and the period is locked. It cannot be undone.`,
		confirm: 'Post',
		posted: (count: number, date: string) =>
			`${count === 1 ? '1 voucher was' : `${count} vouchers were`} posted. Posted through ${date}.`,
		planChanged: 'Something was entered or changed since the plan was shown. Here is the new one.',
		correct: 'Correct',
		correctTitle: (voucher: string) => `Correct voucher ${voucher}`,
		correctBody:
			'A posted voucher is not changed. A correcting entry is made that takes it back, line by line. It is not posted until its period is.',
		correctDate: 'The date of the correction',
		reason: 'Reason',
		reasonMissing: 'Say why the correction is made.',
		withReplacement: 'Also make a copy of the voucher to put right',
		makeCorrection: 'Make the correction',
		corrected: 'The correcting entry is made.',
		correctedWithCopy: 'The correcting entry is made. Here is the copy to put right.',
		signature: 'Signature',
		openVoucher: (voucher: string) => `Open the voucher ${voucher}`,
		unposted: 'not posted'
	},
	quick: {
		label: 'Quick line',
		help: 'A whole voucher on one line: date, text and ACCOUNT:AMOUNT for each line. A minus or a k is credit, = is what is left. Or /template and an amount for a voucher template. Enter puts the line in the table, Ctrl+Enter saves at once.',
		placeholder: '15 Rent for January 5010:12000 1930:=',
		preview: 'How the line is read',
		noText: '(no text)',
		keepsDate: 'the date in the table',
		problems: {
			'quick.no-lines': () => 'The line has no lines of a voucher. Write ACCOUNT:AMOUNT for each.',
			'quick.account-unknown': (part: string) => `${part}: there is no such account.`,
			'quick.account-heading': (part: string) =>
				`${part}: nothing can be entered on a heading account.`,
			'quick.amount-invalid': (part: string) => `${part}: the amount cannot be read.`,
			'quick.foreign-invalid': (part: string) =>
				`${part}: the amount in the account's currency cannot be read.`,
			'quick.two-rests': () => 'Only one line can have = for its amount.',
			'quick.nothing-to-balance': () => 'There is nothing for = to balance.',
			'quick.template-unknown': (part: string) => `${part}: there is no such voucher template.`,
			'quick.template-ambiguous': (part: string) =>
				`${part}: several voucher templates begin so. Write more of the name.`
		}
	},
	theme: {
		label: 'Appearance',
		system: 'Follow the system',
		systemNow: (current: string) => `Follow the system (${current} right now)`,
		light: 'Light',
		dark: 'Dark'
	},
	language: {
		label: 'Language',
		sv: 'Svenska',
		en: 'English'
	},
	palette: {
		open: 'Search or go to …',
		title: 'Commands',
		description: 'Search for a view or an action.',
		placeholder: 'Type to search …',
		empty: 'Nothing matches.',
		goTo: 'Go to',
		actions: 'Actions',
		shortcuts: 'The keyboard'
	},
	shortcuts: {
		title: 'The keyboard',
		description: 'Everything in GnuCash SE can be done without a mouse.',
		openPalette: 'Open the command palette',
		toggleSidebar: 'Show or hide the sidebar',
		showShortcuts: 'Show this help',
		closeDialog: 'Close a dialog',
		nextField: 'Next field',
		previousField: 'Previous field',
		saveVoucher: 'Save the voucher',
		nextFieldEnter: 'Next field when entering a voucher',
		rowUpDown: 'The same column in the line above or below',
		fillRest: 'Fill in what is left (in an amount field)',
		newLine: 'New line',
		removeLine: 'Remove the line',
		openAccounts: 'Open the list of accounts'
	},
	device: {
		title: 'Sign a program in',
		lead: 'Type the code that the program shows, for example after the command gcse login.',
		code: 'Code',
		codeHelp: 'Eight letters, such as BCDF-GHJK.',
		codeInvalid: 'A code is eight letters. Check what the program shows.',
		look: 'Continue',
		asks: (name: string) => `${name} asks to sign in as you`,
		asksLead: (user: string) =>
			`The program may do what you (${user}) may do through the API. It stays signed in until you end it under My account, or until it has not been used for 30 days.`,
		program: 'Program',
		address: 'Asks from',
		askedAt: 'Asked',
		warning:
			'Say yes only if you started this yourself and the code is the one that your own program shows. If somebody else asked you to type the code, say no.',
		approve: 'Yes, sign the program in',
		deny: 'No',
		approved: 'The program is signed in',
		approvedLead:
			'You can close this page. The sign-in is listed under My account and can be ended there.',
		denied: 'The program was not signed in',
		another: 'Type another code',
		toAccount: 'To My account',
		viaDevice: 'A program that you signed in with a code',
		signIn: 'Sign a program in with a code'
	},
	desk: {
		nav: 'Account and administration',
		companies: 'Companies',
		account: 'My account',
		users: 'Users',
		allCompanies: 'All companies',
		log: 'Log',
		mail: 'E-mail',
		email: 'E-mail address',
		emailColumn: 'E-mail',
		emailHelp: 'Where the link for the password can be sent.',
		sendLink: 'Send the link by e-mail',
		sendLinkNeedsAddress: 'Give an e-mail address to send the link.',
		sendLinkNoAccount: 'The server has no mail account. It is set up under E-mail.',
		sendNewLink: 'Send a new link by e-mail',
		editUser: 'Change name and e-mail',
		linkSentTitle: (username: string) => `The link for ${username} is sent`,
		linkSentBody: (to: string) => `The link went by e-mail to ${to}. It is not shown here.`,
		linkNotSent: (to: string) =>
			`The link could not be sent to ${to}. Hand it over another way; it is shown once.`,
		copy: 'Copy',
		copied: 'Copied.',
		never: 'Never',
		actions: 'Actions',
		loadFailed: 'It could not be read.',
		passwordTitle: 'Password',
		passwordHelp:
			'When you change your password you are signed out of every other browser. Your API keys are not affected: revoke them below if someone else may have had access to the account.',
		currentPassword: 'Current password',
		changePassword: 'Change password',
		passwordChanged: 'The password is changed.',
		sessionsTitle: 'Browsers signed in',
		sessionsHelp: 'This is where you are signed in. Sign out a browser that you no longer use.',
		browser: 'Browser',
		unknownBrowser: 'Unknown browser',
		signedInAt: 'Signed in',
		lastSeen: 'Last used',
		thisBrowser: 'This one',
		signOutSession: 'Sign out',
		signOutSessionOf: (browser: string) => `Sign out ${browser}`,
		sessionEnded: 'The browser is signed out.',
		keysTitle: 'API keys',
		keysHelp:
			'A key lets a program, such as gcse, work as you. It can be limited to one company and to one role.',
		newKey: 'New key',
		newKeyBody:
			'The key is shown once, when it has been made. Save it where the program will use it.',
		keyName: 'Name',
		keyNameHelp: 'For example which program is to use it.',
		keyCompany: 'Company',
		keyAllCompanies: 'All my companies',
		keyRole: 'Highest role',
		keyOwnRole: 'The same as mine',
		keyExpires: 'Good until',
		keyExpiresHelp: 'Leave empty for a key without an end date.',
		keyCreated: 'Made',
		keyLastUsed: 'Last used',
		keyState: 'State',
		keyGood: 'Good',
		keyRevoked: 'Revoked',
		keyExpired: 'Expired',
		revoke: 'Revoke',
		revokeKey: (name: string) => `Revoke ${name}`,
		keyRevokedNow: 'The key is revoked.',
		noKeys: 'You have no keys.',
		keyMadeTitle: 'The key is made',
		keyMadeBody: 'Copy the key now. It is not shown again.',
		theKey: 'Key',
		create: 'Create',
		done: 'Done',
		usersTitle: 'Users',
		usersHelp:
			'A user is never removed and a user name is never used again, since the name is the signature in the books. One who is to have no access is disabled.',
		addUser: 'New user',
		addUserBody:
			'The user chooses their own password with a link that you are given when the account is made, and hand over.',
		username: 'User name',
		usernameHelp:
			'3–64 characters: a–z, 0–9, full stop, underscore, @ and hyphen. Cannot be changed.',
		displayName: 'Name',
		organisationAdministrator: 'Administrator of the organisation',
		administratorBadge: 'Administrator',
		state: 'State',
		states: { invited: 'Has not chosen a password', active: 'Active', disabled: 'Disabled' },
		lastLogin: 'Last signed in',
		actionsFor: (username: string) => `Actions for ${username}`,
		newLink: 'New link for a password',
		disable: 'Disable',
		enable: 'Let in again',
		makeAdministrator: 'Make administrator',
		removeAdministrator: 'Remove the administrator role',
		userChanged: 'The user is changed.',
		linkTitle: (username: string) => `Link for ${username}`,
		linkBody:
			'Hand the link over so that only the user sees it. Whoever has the link can choose the password. The link is good once.',
		linkExpires: (time: string) => `Good until ${time}.`,
		theLink: 'Link',
		companiesTitle: 'All companies',
		companiesHelp:
			'You see every company of the organisation and see to their members. The books of a company you open only if you have a role there.',
		addCompany: 'New company',
		addCompanyBody:
			'You become the administrator of the company. The chart of accounts is read from the template you choose.',
		companyName: 'Name of the company',
		chart: 'Chart of accounts',
		noChart: 'None (add accounts yourself)',
		bookLanguage: 'Language of the books',
		bookLanguageHelp: 'Account names and reports are written in it. Cannot be changed later.',
		companyMade: (name: string) => `${name} is made.`,
		myRole: 'My role',
		noRole: 'None',
		open: 'Open',
		openCompany: (name: string) => `Open ${name}`,
		members: 'Members',
		removeTitle: 'Remove the company',
		removeHelp:
			'The company is gone for all of its members. The books and the supporting documents are not deleted: they are moved to the trash of the server, where whoever runs it finds them. By law, real books are kept for seven years after the fiscal year.',
		remove: 'Remove the company …',
		removeDialogTitle: (name: string) => `Remove ${name}?`,
		removeDialogBody:
			'Nobody reaches the company any more, and its own API keys stop working. It cannot be undone here in the web client.',
		removeName: 'Write the name of the company to confirm',
		removeConfirm: 'Remove',
		removed: (name: string) => `${name} is removed.`,
		membersOf: (name: string) => `Members of ${name}`,
		membersTitle: 'Members',
		membersHelp:
			'Whoever has a role in the company reaches its books. The role decides what the user may do.',
		addMember: 'Add a member',
		memberUsernameHelp: 'Type the user name exactly.',
		role: 'Role',
		roleOf: (username: string) => `Role of ${username}`,
		removeMember: (username: string) => `Remove ${username}`,
		memberSet: 'The role is saved.',
		memberRemoved: 'The member is removed.',
		memberSince: 'Member since',
		logTitle: 'Log',
		logHelp:
			"Sign-ins, and changes to users, links, keys, members and companies. What is done in a company's books is in the company's processing history.",
		companyLogTitle: 'Latest changes',
		logCompany: 'Company',
		logAll: 'All',
		when: 'Time',
		who: 'Who',
		what: 'Event',
		about: 'About',
		more: 'Show more',
		noEntries: 'Nothing is logged.',
		unknownUser: '(unknown user name)',
		logActions: {
			'login.succeeded': 'Signed in',
			'login.failed': 'Failed sign-in',
			logout: 'Signed out',
			'session.ended': 'Signed a browser out',
			'password.changed': 'Changed password',
			'password.chosen': 'Chose a password with a link',
			'user.created': 'Added a user',
			'user.changed': 'Changed a user',
			'link.created': 'Made a link for a password',
			'key.created': 'Made an API key',
			'key.revoked': 'Revoked an API key',
			'member.set': 'Gave a role in a company',
			'member.removed': 'Took a role in a company away',
			'company.created': 'Made a company',
			'company.removed': 'Removed a company',
			'company.backed-up': 'Backed up a company',
			'gateway.initialised': 'Set up the server',
			'gateway.database-moved': "Moved the server's own database",
			'gateway.backed-up': 'Backed up the whole server',
			'gateway.restored': 'Read in a backup of the whole server',
			'mail.account-set': 'Set a mail account',
			'mail.account-removed': 'Took a mail account away',
			'two-factor.enabled': 'Turned two-step verification on',
			'two-factor.disabled': 'Turned two-step verification off',
			'two-factor.reset': 'Reset two-step verification',
			'two-factor.recovery-codes': 'Made new recovery codes',
			'two-factor.recovery-used': 'Signed in with a recovery code',
			'sign-in.settings-changed': 'Changed the sign-in settings',
			'sign-in-service.added': 'Added a sign-in service',
			'sign-in-service.changed': 'Changed a sign-in service',
			'sign-in-service.removed': 'Removed a sign-in service',
			'sign-in.linked': 'Was linked to a sign-in service',
			'sign-in.unlinked': 'Removed a link to a sign-in service',
			'sign-in.user-created': 'Became a user through a sign-in service',
			'sign-in.failed': 'Failed sign-in through a sign-in service',
			'guest.asked': 'Asked a guest in',
			'guest.accepted': 'Accepted an invitation',
			'guest.declined': 'Declined an invitation',
			'guest.left': 'Left the organisation',
			'guest.removed': 'Removed a guest',
			'guest.withdrawn': 'Withdrew an invitation',
			'organisation.created': 'Added an organisation',
			'organisation.changed': 'Changed an organisation',
			'registration.asked': 'Registered',
			'registration.confirmed': 'Confirmed the e-mail address of a registration',
			'registration.approved': 'Approved a registration',
			'registration.refused': 'Refused a registration',
			'owner.set': 'Made the one who looks after the server',
			'owner.unset': 'No longer looks after the server'
		}
	},
	organisations: {
		signInAt: (name: string) => `You are signing in at ${name}.`,
		pageUnknown: 'There is no organisation with that address. You can sign in all the same.',
		notMemberTitle: 'You are not in that organisation',
		notMemberBody:
			'The address belongs to an organisation that you are not a member of, or that is not there.',
		toStart: 'To the start page',
		choose: 'Organisation',
		invited: (name: string) => `${name} has asked you in.`,
		invitedMany: (count: number) => `${count} organisations have asked you in.`,
		answer: 'Answer under My account',
		shutBanner: (name: string) =>
			`${name} has been shut by whoever looks after the server. Nothing in the organisation can be reached.`,
		title: 'Organisations',
		help: 'Your account belongs to one organisation, your home. Other organisations on the server can ask you in as a guest. You reach nothing in an organisation until you have said yes.',
		name: 'Organisation',
		status: 'You are',
		home: 'Home',
		guest: 'Guest',
		administrator: 'Administrator',
		pending: 'Asked in',
		suspended: 'Shut',
		current: 'Chosen',
		askedBy: (who: string) => `Asked in by ${who}`,
		accept: 'Accept',
		acceptOf: (name: string) => `Accept ${name}`,
		decline: 'Decline',
		declineOf: (name: string) => `Decline ${name}`,
		leave: 'Leave',
		leaveOf: (name: string) => `Leave ${name}`,
		leaveTitle: (name: string) => `Leave ${name}?`,
		leaveBody:
			'You lose your roles in the companies of the organisation, and your API keys for it stop working. Your account is not affected.',
		accepted: (name: string) => `You are now in ${name}.`,
		declined: (name: string) => `You have declined ${name}.`,
		left: (name: string) => `You have left ${name}.`,
		switchTo: 'Switch to',
		switchToOf: (name: string) => `Switch to ${name}`,
		guestBadge: 'Guest',
		pendingBadge: 'Has not answered',
		inviteGuest: 'Ask a guest in',
		inviteGuestBody:
			'A guest has their account in another organisation on the server and signs in as usual. The guest has to say yes before they can be given roles in the companies.',
		guestUsernameHelp: 'Type the user name exactly.',
		guestInvited: (username: string) => `${username} has been asked in.`,
		removeGuest: 'Remove from the organisation',
		withdrawInvitation: 'Withdraw the invitation',
		removeGuestTitle: (username: string) => `Remove ${username} from the organisation?`,
		removeGuestBody:
			"The guest loses their roles in the companies of the organisation. The account stays in the guest's own organisation.",
		removeGuestConfirm: 'Remove',
		guestRemoved: (username: string) => `${username} is no longer in the organisation.`,
		pageNav: 'The organisation',
		pageTitle: 'The organisation',
		pageHelp:
			"The name is shown to everybody who is in the organisation. The short name is in the address of the sign-in page, where the organisation's own sign-in services are shown.",
		nameLabel: 'Name',
		shortName: 'Short name',
		shortNameHelp: 'Changed by whoever looks after the server.',
		signInAddress: 'Sign-in page',
		renamed: 'The name has been changed.',
		companiesCount: 'Companies',
		usersCount: 'Users',
		serverNav: 'The server',
		serverTitle: 'Organisations on the server',
		serverHelp:
			'You look after the server: you add organisations, rename them and shut them. You see nothing in the organisations: no companies, users or logs.',
		add: 'New organisation',
		addBody:
			'The organisation gets its first administrator at once. A new user gets a link to choose a password with. Somebody who already has an account on the server is asked in and is the administrator once they have said yes.',
		shortNameMade: 'Leave empty to make it out of the name. 2–40 characters: a–z, 0–9 and hyphen.',
		firstAdministrator: 'First administrator',
		adminNewOnly: 'A name and an e-mail address are given only for a new user.',
		madeInvitedTitle: (name: string) => `${name} has been added`,
		madeInvited: (username: string) =>
			`${username} already has an account on the server and has been asked in as the administrator. The organisation has no administrator until the invitation is answered.`,
		state: 'State',
		active: 'Active',
		created: 'Added',
		edit: 'Change name, short name and limits',
		editTitle: (name: string) => `Change ${name}`,
		shortNameWarning:
			'A new short name changes the address of the sign-in page. The old address stops working.',
		suspend: 'Shut',
		reopen: 'Open again',
		suspendTitle: (name: string) => `Shut ${name}?`,
		suspendBody:
			'Nobody gets into the organisation, and its companies are stopped. Nothing is removed, and the organisation can be opened again.',
		suspendedNow: (name: string) => `${name} has been shut.`,
		reopened: (name: string) => `${name} has been opened again.`,
		changed: 'The organisation has been changed.',
		actionsFor: (name: string) => `Actions for ${name}`,
		none: 'The server has no organisations.',
		serverLogTitle: 'The log of the server',
		serverLogHelp:
			'What belongs to the server as a whole: organisations that were added, changed and shut, and who looks after the server. What is done in an organisation is in the log of that organisation.',
		usageTitle: 'Usage',
		usageHelp:
			"What the organisation has of what it may have. The limits are set by the server's owner. A limit never stops the bookkeeping: what is refused is new companies, new users, new files and e-mail.",
		usageWhat: 'What',
		usageUsed: 'Used',
		usageLimit: 'Limit',
		usageUsers: 'Users and invited',
		usageStorage: 'Storage',
		usageMail: 'E-mail in the last hour',
		usageFull: 'Full',
		usageNoLimit: 'No limit',
		usageMeasured: (time: string) => `The storage was measured ${time}.`,
		quotasTitle: 'Limits',
		quotasHelp:
			'Leave a field empty for no limit. A lower limit never takes away what is there already.',
		quotaStorage: 'Storage (MB)',
		quotaMail: 'E-mail an hour',
		companiesOf: (name: string) => `Companies in ${name}`
	},
	registration: {
		title: 'Register an organisation',
		sentTitle: 'Confirm your e-mail address',
		waitingTitle: 'Waiting for approval',
		linkInvalidTitle: 'The link is not good',
		introApproval:
			"You get an organisation of your own on the server and become its administrator. First you confirm your e-mail address, then the registration is approved by the server's owner.",
		introOpen:
			'You get an organisation of your own on the server and become its administrator, as soon as you have confirmed your e-mail address.',
		sent: (email: string) =>
			`A message has been sent to ${email}. Open the link in it to confirm the address.`,
		sentUntil: (time: string) => `The link is good until ${time}.`,
		waiting:
			"The e-mail address is confirmed. You get a message when the server's owner has answered.",
		toSignIn: 'To the sign-in',
		linkInvalid: 'The link has been used already, is too old or is wrong.',
		again: 'Begin again',
		closed: 'The server takes no registrations.',
		organisation: 'Name of the organisation',
		organisationHelp: 'The name of the company or the firm, for example. It can be changed later.',
		name: 'Your name',
		username: 'User name',
		email: 'E-mail address',
		emailHelp: 'The link that confirms the address is sent here.',
		submit: 'Register',
		noAccount: 'No account?',
		link: 'Register an organisation',
		listTitle: 'Registrations',
		listHelpApproval:
			"Those who have confirmed their e-mail address wait for your answer. An approval makes the organisation with the server's default limits and sends a link to choose a password with.",
		listHelpOpen:
			'Anyone may register: whoever confirms an e-mail address gets an organisation at once. Those who have registered are listed here.',
		listHelpClosed:
			'The server takes no registrations. Those who registered while it did are listed here.',
		listNone: 'Nobody has registered.',
		asked: 'Confirmed',
		approve: 'Approve',
		refuse: 'Refuse',
		approveOne: (name: string) => `Approve ${name}`,
		refuseOne: (name: string) => `Refuse ${name}`,
		approved: 'Approved',
		refused: 'Refused',
		approveTitle: (name: string) => `Approve ${name}?`,
		refuseTitle: (name: string) => `Refuse ${name}?`,
		approveBody: (username: string) =>
			`The organisation is made, and ${username} becomes its administrator and gets a link to choose a password with.`,
		refuseBody: (email: string) =>
			`Nothing is made. A message about the refusal is sent to ${email}.`,
		approvedTitle: (name: string) => `${name} has been made`,
		refusedTitle: (name: string) => `${name} has been refused`,
		told: (email: string) => `A message has been sent to ${email}.`,
		notTold:
			'The message could not be sent. Tell the person some other way; with an approval, the link to choose a password with is here.'
	},
	local: {
		title: 'Companies',
		intro:
			'Every company opens in a window or tab of its own. This page is the way to the other companies.',
		none: 'There are no companies here yet. Set up a new one, move one here from another program with a SIE file, or read in a backup.',
		list: 'The companies on this computer',
		open: 'Open',
		openCompany: (name: string) => `Open ${name} in a window of its own`,
		opensApart: 'opens in a window of its own',
		add: 'New company',
		addBody:
			'The company is kept on this computer. The chart of accounts is read from the template you choose, or comes with the books from another program.',
		startWith: 'Begin with',
		fromSie: 'Books from another program (SIE file)',
		fromSieHelp:
			"The company is set up empty. You choose the SIE file in the next step, in the company's window.",
		made: (name: string) => `${name} is set up.`,
		madeOpen: 'Open the company',
		madeSie: 'Open the company and read in the SIE file',
		more: (name: string) => `More for ${name}`,
		backUp: 'Back up',
		backingUp: 'Backing up …',
		backedUp: (file: string) => `The backup ${file} is saved.`,
		backups: 'Backups',
		backupsHelp:
			"A backup is a single file with the company's books and all its supporting documents. Copy the files from the folder below to another disk or another computer. A file that is to be read in is put in the same folder.",
		backupDirectory: 'The folder for backups',
		noBackups: 'There are no backups in the folder.',
		backupFile: 'File',
		backupCompany: 'Company',
		backupMade: 'Saved',
		backupSize: 'Size',
		backupDocuments: 'Documents',
		refresh: 'Read the folder again',
		restore: 'Read in',
		restoreOf: (file: string) => `Read in ${file}`,
		restoring: 'Reading in …',
		restored: (name: string) => `${name} is read in from the backup.`,
		restoredIncomplete: (missing: number, changed: number) =>
			`Not all supporting documents came along as they were: ${missing} are missing and ${changed} have changed. Check the company's documents.`,
		restoreExists:
			'The company is already on this computer. Remove it first if the backup is what is to be kept.',
		remove: 'Remove …',
		removeBody:
			'The company disappears from the list. The books and the supporting documents are not deleted: they are moved to the folder for removed companies. Consider taking a backup first. Real books must by law be kept for seven years after the fiscal year.',
		where: 'Where the files are',
		whereHelp: 'Everything that the program saves is on this computer, in these folders.',
		whereCompanies: 'The companies, a folder for each',
		whereBackups: 'Backups',
		whereTrash: 'Removed companies',
		copy: 'Copy the path',
		copied: 'The path is copied.',
		quit: 'Quit GnuCash SE',
		quitBody:
			'The program ends, and the windows with companies stop working. What is saved is kept.',
		quitHelp: (minutes: number) =>
			`The program also ends by itself ${minutes} minutes after the last window has been closed.`,
		quitConfirm: 'Quit',
		endedTitle: 'GnuCash SE has ended',
		ended:
			'You can close the window. Start the program from the application menu when you want to go on.',
		goneTitle: 'The program does not answer',
		gone: 'GnuCash SE has probably ended. Start the program from the application menu again.',
		entryTitle: 'Open GnuCash SE again',
		entry:
			'This window is no longer let in to the program. Start GnuCash SE from the application menu, and a new window opens.',
		allCompanies: 'All companies'
	},
	twoFactor: {
		title: 'Two-step verification',
		on: 'On',
		off: 'Off',
		column: 'Two-step verification',
		help: 'With two-step verification you sign in with your password and a code from an authenticator app on your phone. Someone who has got hold of the password does not get in.',
		onSince: (time: string) => `On since ${time}.`,
		codesLeft: (count: number) =>
			count === 1 ? 'One recovery code is left.' : `${count} recovery codes are left.`,
		fewCodesLeft:
			'The recovery codes are nearly used up. Make new ones, so that you get in if the phone is lost.',
		requiredHere:
			'The organisation asks for two-step verification of everyone who signs in with a password.',
		turnOnStart: 'Turn two-step verification on',
		setupIntro:
			'You need an authenticator app on your phone, such as Aegis, FreeOTP or the one in your password manager. Begin by typing your password again.',
		passwordAgain: 'Password',
		continue: 'Continue',
		scan: 'Scan the QR code with the authenticator app. If it cannot be scanned, type the key into the app instead.',
		qrAlt: 'QR code with the key for the authenticator app',
		secret: 'Key',
		firstCode: 'Type the code that the app shows now',
		turnOn: 'Turn on',
		isOn: 'Two-step verification is on.',
		othersSignedOut: 'Other browsers where you were signed in have been signed out.',
		codesHeading: 'Recovery codes for GnuCash SE',
		codesTitle: 'Recovery codes',
		codesHelp:
			'Each recovery code signs in once in place of a code from the app, if the phone is gone. Keep them somewhere safe, such as your password manager or on paper. They are not shown again.',
		copyCodes: 'Copy the codes',
		codesSaved: 'I have saved the codes',
		newCodes: 'New recovery codes …',
		newCodesBody: 'The old recovery codes stop working when the new ones have been made.',
		makeCodes: 'Make new codes',
		newCodesDone: 'New recovery codes',
		newCodesDoneBody: 'The old ones work no more.',
		turnOff: 'Turn off',
		turnOffTitle: 'Turn two-step verification off',
		turnOffBody:
			'After that the password is enough to sign in. The key in the app and the recovery codes stop working.',
		turnedOff: 'Two-step verification is off.',
		code: 'Code',
		codeHelp: 'Six digits from the authenticator app, or a recovery code.',
		signInTitle: 'Two-step verification',
		signInAs: (username: string) => `Signing in as ${username}.`,
		back: 'Back',
		lost: 'Without both the phone and the recovery codes? Ask an administrator to reset two-step verification.',
		enrolTitle: 'Turn two-step verification on',
		enrol: 'The organisation asks for two-step verification. Turn it on to go on. It is done once.',
		settingsTitle: 'Sign-in',
		settingsHelp:
			'How the users of the organisation sign in. Each turns two-step verification on for themselves under My account.',
		require: 'Ask everyone for two-step verification',
		requireHelp:
			'Whoever signs in with a password and has not turned two-step verification on has to do so before anything else can be reached. It holds for those who are signed in already too. API keys are not affected.',
		usersWithFactor: (count: number, total: number) =>
			`${count} of ${total} active users have turned two-step verification on.`,
		settingsSaved: 'The setting is saved.',
		reset: 'Reset two-step verification …',
		resetTitle: (username: string) => `Reset two-step verification for ${username}?`,
		resetBody:
			'For one who has lost both the phone and the recovery codes. The user then signs in with the password alone, and is signed out everywhere. Make sure that it really is the user who asks.',
		resetConfirm: 'Reset',
		resetDone: (username: string) => `Two-step verification for ${username} is reset.`
	},
	signInServices: {
		title: 'Sign-in services',
		help: 'With a sign-in service (OpenID Connect), the users sign in with the account they already have with the organisation. The sign-in page gets a button for each service that is on. The password here works as before.',
		none: 'No sign-in service has been added.',
		add: 'Add service',
		addTitle: 'Add a sign-in service',
		editTitle: (name: string) => `Change ${name}`,
		name: 'Name',
		nameHelp: 'What the button on the sign-in page says.',
		id: 'Short name',
		idHelp:
			'2–32 characters: a–z, 0–9 and hyphens. It is in the address below and cannot be changed later.',
		issuer: 'Issuer',
		issuerHelp:
			'The address of the service, exactly as the service names itself. Begins with https://.',
		issuerChangeHelp:
			'With another issuer, the users’ links to the service are taken away, those who signed in through it are signed out, and the client secret has to be given again.',
		clientId: 'Client ID',
		clientSecret: 'Client secret',
		clientSecretHelp: 'Kept sealed on the server and never shown again.',
		clientSecretKeep: 'Leave empty to keep the one that is saved.',
		callback: 'Address to register with the service',
		callbackHelp: 'Enter the address at the service as an allowed redirect URI.',
		callbackNeedsId: 'The address is shown once the short name is filled in.',
		trustEmail: 'Link users by verified e-mail address',
		trustEmailHelp:
			'The first time someone signs in through the service, they are linked to the user here who has the same e-mail address, if the service says the address is verified. Turn it on only for a service that the organisation itself controls: whoever controls the service decides who becomes whom.',
		createUsers: 'Create users at their first sign-in',
		createUsersHelp:
			'One whom the service knows and who has no user here gets one, without roles in any company. Otherwise the user has to be added here first.',
		enabled: 'On',
		enabledHelp:
			'A service that is turned off leaves the sign-in page, and those who signed in through it are signed out.',
		on: 'On',
		off: 'Off',
		state: 'State',
		linked: 'Linked users',
		trustsEmail: 'Links by e-mail address',
		createsUsers: 'Creates users',
		edit: 'Change …',
		remove: 'Remove …',
		actionsFor: (name: string) => `Actions for ${name}`,
		added: (name: string) => `${name} has been added.`,
		saved: (name: string) => `${name} has been saved.`,
		removeTitle: (name: string) => `Remove ${name}?`,
		removeBody: (users: number) =>
			users === 0
				? 'The button leaves the sign-in page.'
				: users === 1
					? 'The button leaves the sign-in page. One user is linked to the service: the link is taken away, and if the user signed in through the service they are signed out. The user remains and signs in with a password from then on.'
					: `The button leaves the sign-in page. ${users} users are linked to the service: the links are taken away, and those who signed in through the service are signed out. The users remain and sign in with a password from then on.`,
		removeConfirm: 'Remove',
		removed: (name: string) => `${name} has been removed.`,
		column: 'Sign-in service',
		unlink: (service: string) => `Remove the link to ${service} …`,
		unlinkTitle: (username: string, service: string) =>
			`Remove the link between ${username} and ${service}?`,
		unlinkBody:
			'The user is signed out where they signed in through the service. Their next sign-in through the service links them again only if the settings of the service allow it.',
		unlinkConfirm: 'Remove the link',
		unlinked: (username: string, service: string) =>
			`${username} is no longer linked to ${service}.`,
		viaService: 'Through a sign-in service',
		viaProxy: "Through the server's sign-in"
	},
	parties: {
		customer: {
			title: 'Customers',
			add: 'New customer',
			empty: 'There are no customers yet.',
			formHelp: 'This is written on new invoices. An issued invoice does not change.',
			vat: 'What is sold is taxed as',
			paymentDaysHelp: 'Leave it empty for the terms in the invoice settings.',
			language: 'Language of the invoice',
			account: 'Account for receivables',
			removeBody: 'The customer is removed from the register. It has no invoices.'
		},
		supplier: {
			title: 'Suppliers',
			add: 'New supplier',
			empty: 'There are no suppliers yet.',
			formHelp: 'This is suggested when an invoice from the supplier is entered.',
			vat: 'What is bought is taxed as',
			paymentDaysHelp: 'Leave it empty for the terms in the invoice settings.',
			language: 'Language',
			account: 'Account for payables',
			removeBody: 'The supplier is removed from the register. It has no invoices.'
		},
		search: 'Search',
		searchPlaceholder: 'Name, number or city',
		showHidden: 'Show hidden',
		shown: (count: number) => `${count} shown`,
		fetchMore: 'Show more',
		noMatch: 'Nothing matches the selection.',
		name: 'Name',
		number: 'Number',
		numberNext: 'Next',
		person: 'Private person',
		privatePerson: 'Private person',
		organisationNumber: 'Organisation number',
		personalNumber: 'Personal identity number',
		vatNumber: 'VAT number',
		address: 'Address',
		street: 'Street or box',
		postalCode: 'Postal code',
		city: 'City',
		country: 'Country',
		countryHelp: 'Two letters. Empty is Sweden.',
		contact: 'Contact',
		contactHelp: 'Suggested as Your reference.',
		email: 'E-mail',
		phone: 'Telephone',
		vatWays: {
			domestic: 'Sweden, with VAT',
			construction: 'Sweden, reverse charge in construction',
			eu: 'A business in another EU country',
			export: 'A country outside the EU',
			import: 'A country outside the EU'
		},
		paymentDays: 'Payment terms, days',
		payTo: 'Paid to',
		more: 'Language, currency, account and note',
		asSettings: 'As in the settings',
		languages: { sv: 'Swedish', en: 'English' },
		currency: 'Currency',
		accountHelp: 'Leave it empty for the usual account.',
		note: 'Note',
		noteHelp: 'Only for you. It is never written on an invoice.',
		hidden: 'Hidden: not suggested on new invoices',
		editTitle: (name: string) => `Change ${name}`,
		saved: (name: string) => `${name} is saved`,
		added: (name: string) => `${name} is added`,
		removed: (name: string) => `${name} is removed`,
		remove: (name: string) => `Remove ${name}`,
		removeTitle: (name: string) => `Remove ${name}?`,
		remarks: {
			'organisation-number.check-digit':
				'The check digit of the organisation number or personal identity number is wrong.',
			'plusgiro.check-digit': 'The check digit of the plusgiro number is wrong.',
			'vat-number.missing': 'The VAT number is missing, and is needed for these sales.'
		}
	},
	articles: {
		title: 'Articles',
		add: 'New article',
		empty: 'There are no articles yet. An invoice does not need them, but they save typing.',
		searchPlaceholder: 'Name or number',
		formHelp: 'A line of an invoice is filled in with this, and can then be changed.',
		text: 'More text',
		textHelp: 'Written below the name on the invoice.',
		kind: 'Kind',
		kinds: { service: 'Service', goods: 'Goods' },
		price: 'Price without VAT',
		unit: 'Unit',
		unitExample: 'pcs, h',
		vat: 'VAT',
		account: 'Sales account',
		accountHelp: 'Leave it empty for the account that goes with the VAT.',
		removeBody: 'The article is removed from the register. Invoices that have it do not change.'
	},
	invoices: {
		title: 'Invoices',
		newTitle: 'New invoice',
		draftTitle: 'Draft invoice',
		creditDraft: 'Draft credit note',
		creditOf: (number: string) => `Credit invoice ${number}`,
		invoiceNumber: (number: string) => `Invoice ${number}`,
		creditNumber: (number: string) => `Credit note ${number}`,
		creditShort: '(credit)',
		customer: 'Customer',
		number: 'Invoice number',
		date: 'Invoice date',
		dateHelp: 'Empty: the day it is issued.',
		due: 'Due date',
		dueHelp: 'Empty: according to the terms.',
		byTerms: 'According to the terms',
		total: 'Amount',
		reference: 'OCR or reference',
		voucher: 'Voucher',
		lines: 'Invoice lines',
		article: 'Article',
		noArticle: 'No article matches. Write the text on the line instead.',
		quantity: 'Quantity',
		unit: 'Unit',
		price: 'Unit price',
		discount: 'Discount %',
		vat: 'VAT',
		sum: 'Sum',
		orAmount: 'Or an amount',
		showAccounts: 'Show accounts',
		text: 'Text before the lines',
		textHelp: 'Written on the invoice.',
		more: 'References, delivery, language and currency',
		yourReference: 'Your reference',
		ourReference: 'Our reference',
		order: 'Your order number',
		delivered: 'Day of delivery',
		deliveredHelp: 'If it is another than the invoice date.',
		deliveredFrom: 'Delivered from',
		language: 'Language',
		asCustomer: 'As the customer has it',
		creditsText: 'Which invoice it credits',
		creditsInvoice: 'Credits',
		showInvoice: 'Show the invoice',
		exemptNote: 'Why no VAT is charged',
		exemptNoteHelp: 'Only if it is something else than what is written by itself.',
		pricesWithVat: 'The prices include VAT',
		rate: (currency: string, own: string) => `Rate: 1 ${currency} in ${own}`,
		rateHelp: 'The rate of the invoice date. The one used last is suggested.',
		changeCustomer: 'Change the customer',
		net: 'Sum without VAT',
		vatOf: (title: string, net: string) => `VAT ${title} on ${net}`,
		rounding: 'Rounding',
		toPay: 'To pay',
		toCredit: 'To credit',
		inOwnCurrency: (own: string) => `In ${own}`,
		vatInOwnCurrency: 'Of which VAT',
		notANumber: 'This is not a number.',
		problemsTitle: 'The invoice could not be saved or issued',
		before: 'Before it can be issued:',
		readAgain: 'Read again',
		remarksTitle: 'To check',
		remarks: {
			'invoice.vat-unusual': 'The VAT of a line is unusual for this customer.',
			'invoice.country-unusual': "The customer's country is unusual for this VAT.",
			'invoice.no-payment-means':
				'The invoice does not say how to pay it. Bankgiro, plusgiro or IBAN is entered in the invoice settings.',
			'invoice.customer-address-missing':
				"The customer's address is missing. That will do for a simplified invoice of 4,000 kr at most.",
			'invoice.entered-at-once':
				'Goods to another EU country are reported by the date of the invoice, so it is entered in the books at once with the cash method too.'
		},
		saveDraft: 'Save draft',
		savedDraft: 'The draft is saved',
		removeDraft: 'Remove the draft',
		removeDraftTitle: 'Remove the draft?',
		removeDraftBody: 'It has no number and is not in the books. It cannot be had back.',
		removedDraft: 'The draft is removed',
		preview: 'Preview',
		issue: 'Issue',
		issueTitle: 'Issue the invoice?',
		issueBody:
			'The invoice gets a number and is entered in the books. After that it cannot be changed, only credited.',
		issueCreditTitle: 'Issue the credit note?',
		issueCreditBody:
			'The credit note gets a number, is entered in the books and is set off against the invoice. After that it cannot be changed.',
		issueCashBody:
			'The invoice gets a number. It is entered in the books when it is paid. After that it cannot be changed, only credited.',
		issueCreditCashBody:
			'The credit note gets a number and is set off against the invoice. After that it cannot be changed.',
		issued: (number: string, credit: boolean) =>
			`${credit ? 'Credit note' : 'Invoice'} ${number} is issued and entered in the books`,
		issuedCash: (number: string, credit: boolean) =>
			`${credit ? 'Credit note' : 'Invoice'} ${number} is issued`,
		leaveTitle: 'Leave without saving?',
		leaveBody: 'What has changed since the draft was saved will be lost.',
		leave: 'Leave',
		mayNotWrite: 'This is a draft. Your role can only read issued invoices.',
		credit: 'Credit',
		creditMade: 'The draft credit note is ready to change and issue',
		pay: 'Enter a payment',
		settleCredit: 'Set off or pay back',
		writeOff: 'Write off as a bad debt',
		settledTitle: 'Payments and set-offs',
		notSettled: 'Nothing is paid.',
		creditNotes: 'Credit notes',
		issuedBy: 'Issued',
		removedExisting: 'The invoice is removed',
		states: {
			draft: 'Draft',
			open: 'Unpaid',
			partly: 'Partly paid',
			overdue: 'Overdue',
			settled: 'Settled',
			overpaid: 'Paid too much',
			'credit-open': 'To set off'
		},
		list: {
			caption: 'Customer invoices, drafts first and then the latest',
			searchPlaceholder: 'Number, customer or OCR',
			show: 'Show',
			selections: {
				all: 'All',
				draft: 'Drafts',
				open: 'Unpaid',
				overdue: 'Overdue',
				issued: 'Issued'
			},
			allCustomers: 'All customers',
			state: 'State',
			sent: 'Sent',
			notSent: 'Not sent',
			reminded: (date: string) => `Reminded ${date}`,
			open: 'Left to pay',
			empty: 'There are no invoices yet.'
		},
		sending: {
			title: 'Sent',
			notSent: 'The invoice has not been sent.',
			elsewhere: 'The invoice was sent from another program.',
			theInvoice: 'The invoice',
			ways: { mail: 'E-mail', post: 'Post', other: 'In another way' },
			mark: 'Mark as sent …',
			markInvoice: 'Mark the invoice as sent',
			markTitle: 'Mark as sent',
			markBody: 'For what was not mailed from here, which is marked by itself.',
			how: 'How was it sent?',
			markNow: 'Mark as sent',
			marked: 'Marked as sent'
		},
		reminders: {
			many: 'Reminders',
			remind: 'Remind …',
			title: (number: string) => `Reminder of invoice ${number}`,
			one: (ordinal: number, number: string) => `Reminder ${ordinal} of invoice ${number}`,
			short: (ordinal: number) => `Reminder ${ordinal}`,
			help: 'The customer is reminded of what is left to pay. Nothing is posted until it is paid.',
			due: 'To be paid by',
			payBy: (date: string) => `to be paid by ${date}`,
			fee: 'Reminder fee',
			feeHelp: 'Empty: no fee.',
			withInterest: 'Ask for late payment interest',
			withCompensation:
				'Ask for the statutory compensation for late payment (businesses and public bodies)',
			textHelp: 'Empty: a standing text in the language of the invoice.',
			comesTo: (ordinal: number) => `Reminder ${ordinal}`,
			open: 'Left to pay of the invoice',
			period: (from: string, to: string, rate: string, amount: string) =>
				`Interest ${from} – ${to}, ${rate} on ${amount}`,
			interestPaid: 'Interest already paid',
			earlierFees: 'Fees for earlier reminders',
			compensation: 'Compensation for late payment',
			earlierCompensation: 'Compensation for late payment from an earlier reminder',
			feesPaid: 'Reminder fees already paid',
			make: 'Create',
			makeAndSend: 'Create and send …',
			made: 'The reminder is created',
			removed: 'The reminder is removed',
			removeBody: 'It has not been sent. It cannot be brought back, but you can create a new one.',
			listHelp:
				'Invoices that have not been paid in time. A reminder becomes a PDF, which can be sent by e-mail.',
			caption: 'Overdue invoices, the oldest first',
			none: 'No invoices are overdue.',
			daysLate: 'Days late',
			last: 'Last reminded',
			never: 'Never',
			count: (count: number) => (count === 1 ? 'once' : `${count} times`),
			overview: 'Overdue customer invoices',
			remarks: {
				'reference-rate.unknown':
					'The reference rate of the central bank is not known for all of the time, so the latest one is used. Enter the new one in the invoice settings.',
				'reminder.fee-again':
					'The customer has been reminded already. Another fee may only be charged if it is reasonable to remind again.',
				'reminder.fee-not-agreed':
					'The invoice says nothing of a reminder fee. It may only be charged if it was agreed before the debt arose.',
				'reminder.invoice-not-sent': 'The invoice is not marked as sent.'
			}
		},
		existing: {
			add: 'Enter an older invoice',
			title: 'An invoice from another program',
			help: 'An unpaid invoice that was issued before you began here. It is in the opening balances and is not entered in the books again, but its payment can be entered here.',
			left: 'Left to pay',
			leftHelp: 'Empty: the whole amount.',
			credit: 'It is a credit note',
			value: (own: string) => `What is left, in ${own}`,
			valueHelp: 'As it is in the books.',
			saved: (number: string) => `Invoice ${number} is entered`,
			badge: 'From another program',
			removeBody: 'It is removed from here. The books do not change.'
		}
	},
	supplierInvoices: {
		title: 'Invoices from suppliers',
		one: 'Invoice from a supplier',
		newTitle: 'New invoice from a supplier',
		caption: 'Invoices from suppliers, the latest first',
		empty: 'There are no invoices from suppliers yet.',
		searchPlaceholder: 'Number, supplier or reference',
		allSuppliers: 'All suppliers',
		supplier: 'Supplier',
		serialShort: 'No.',
		serial: (serial: number) => `Its number here: ${serial}`,
		changeSupplier: 'Change the supplier',
		noPayTo: 'Bankgiro, plusgiro or IBAN is missing',
		payToChanged: 'Changed since the invoice was entered. Compare it with the invoice.',
		total: (currency: string) => `Amount of the invoice, ${currency}`,
		totalHelp: 'With VAT, as it stands on the invoice.',
		creditsNone: 'None that is here',
		lines: 'What it is posted on',
		net: 'Without VAT',
		vatAmount: 'VAT amount',
		linesHelp:
			'Leave the amount of one line empty, and it gets what is left. The VAT is worked out; enter it only if the invoice says something else, or if not all of it may be deducted.',
		more: 'Date in the books, currency and note',
		booked: 'In the books on',
		bookedHelp: 'Empty: the date of the invoice, or the first day that is not posted.',
		enter: 'Enter',
		entered: (serial: number) => `Invoice ${serial} from a supplier is entered`,
		before: 'Before it can be entered:',
		problemsTitle: 'The invoice could not be entered',
		leaveBody: 'The invoice is not entered. What is written will be lost.',
		correct: 'Change',
		correctTitle: (number: string) => `Change invoice ${number}`,
		saveCorrection: 'Save the change',
		corrected: 'The invoice is changed',
		enteredBy: 'Entered',
		withdrawn: 'The invoice is removed',
		voided: 'The invoice is withdrawn and its voucher corrected',
		withdrawPreliminary:
			'The voucher is preliminary and is removed too. The documents go back to the inbox.',
		withdrawPosted: (voucher: string) =>
			`Voucher ${voucher} is posted and is corrected with a new one. The invoice stays as withdrawn.`,
		voidBadge: 'Withdrawn',
		voidNote: 'The invoice is withdrawn and is not to be paid.',
		existingHelp:
			'An unpaid invoice that was posted before you started here. It is in the opening balances and is not entered in the books again, but its payment can be entered here.',
		remarks: {
			'supplier-invoice.number-used':
				'Another invoice from the supplier has the same number. Check that it is not the same invoice.',
			'supplier-invoice.booked-later':
				'The date of the invoice is posted already, so it is put on the first day that is not.',
			'supplier-invoice.reference-check-digit': 'The check digit of the reference is not right.',
			'supplier-invoice.no-payment-means': 'The supplier has no bankgiro, plusgiro or IBAN here.',
			'supplier-invoice.vat-unusual': 'The VAT of a line is unusual for this supplier.',
			'supplier-invoice.no-vat-box':
				'The account of a line with reverse charge is not in the right box of the VAT return. Choose an account for such purchases, or set the contra accounts in the invoice settings.',
			'invoice.entered-at-once':
				'Goods from another EU country are reported by the date of the invoice, so it is entered in the books at once with the cash method too.'
		},
		toPay: 'To pay',
		overview: 'Overdue supplier invoices',
		toPayHelp:
			'Pay at the bank, and then enter here what has been paid. Each invoice gets a voucher of its own.',
		nothingToPay: 'There is nothing to pay.',
		chooseAll: 'Choose all',
		paidOn: 'Paid on',
		paidFrom: 'From the account',
		picked: (count: number, amount: string) =>
			count === 1 ? `1 chosen, ${amount}` : `${count} chosen, ${amount}`,
		registerPaid: 'Enter as paid',
		paid: (count: number) =>
			count === 1 ? 'The payment is entered' : `${count} payments are entered`,
		otherwise: 'Other …',
		otherwiseOne: (number: string) => `Other … ${number}: pay a part, set off or link`
	},
	payments: {
		title: 'Payments',
		empty: 'No payments are entered yet. They are entered from the invoice.',
		type: 'Kind',
		types: {
			payment: 'Payment',
			linked: 'Linked voucher',
			offset: 'Set-off',
			loss: 'Bad debt',
			claim: 'Decision of the tax agency',
			repaid: 'Repaid to the tax agency',
			undone: 'Undone'
		},
		party: 'Customer or supplier',
		ofAll: 'All',
		/** What is said in one way of a customer and in another of a supplier. */
		customer: {
			of: 'From customers',
			party: 'Customer',
			payment: 'Payment',
			happened: 'Money has come in',
			amountForeignHelp: 'What came in on the account.',
			nothingOpen: 'The customer owes nothing.',
			chargeHelp: 'What the bank took from the payment.',
			interestHelp: 'What the customer paid in interest.',
			feeHelp: 'What the customer paid as a reminder fee or as compensation for late payment.'
		},
		supplier: {
			of: 'To suppliers',
			party: 'Supplier',
			payment: 'Payment out',
			happened: 'Money has been paid out',
			amountForeignHelp: 'What was taken from the account.',
			nothingOpen: 'Nothing is owed to the supplier.',
			chargeHelp: 'What the bank took besides the payment.',
			interestHelp: 'What was paid in interest.',
			feeHelp: 'What was paid for a reminder.'
		},
		what: 'What has happened?',
		ways: {
			linked: 'The payment is already in the books',
			offset: 'Set off against a credit note',
			loss: 'The customer does not pay'
		},
		titles: {
			payment: 'Enter a payment',
			linked: 'Link a voucher',
			offset: 'Set off invoices',
			loss: 'Write off as a bad debt'
		},
		help: {
			payment: 'The payment becomes a voucher.',
			linked: 'The voucher says that the invoice is paid. Nothing more is entered in the books.',
			offset: 'The credit note is deducted from the invoice.',
			loss: 'The claim is entered as a loss, and its VAT is taken back.'
		},
		save: {
			payment: 'Enter',
			linked: 'Link',
			offset: 'Set off',
			loss: 'Write off'
		},
		saved: {
			payment: 'The payment is entered',
			linked: 'The voucher is linked',
			offset: 'The invoices are set off',
			loss: 'The loss is entered'
		},
		voucher: 'Voucher',
		voucherHelp: 'Search by number, amount or text.',
		voucherMissing: 'Choose a voucher.',
		amount: (currency: string) => `Amount in ${currency}`,
		amountHelp: 'Empty: all that is left.',
		account: 'Account',
		accountHelp: (number: string) => `Empty: ${number}.`,
		invoices: 'Invoices',
		choose: 'Choose',
		chooseOne: (number: string) => `Choose ${number}`,
		part: 'Paid of it',
		allOfIt: 'All',
		more: 'Bank charge, interest and reminder fee',
		charge: 'Bank charge',
		interest: 'Interest',
		fee: 'Reminder fee or compensation for late payment',
		claimed: (interest: string, fee: string, compensation: string) =>
			`The reminders have also asked for ${[
				interest && `${interest} in interest`,
				fee && `${fee} in fees`,
				compensation && `${compensation} in compensation for late payment`
			]
				.filter(Boolean)
				.join(' and ')}.`,
		takeClaimed: 'Fill it in',
		note: 'Note',
		posted: 'In the books',
		notPosted: 'Nothing is entered in the books.',
		remarks: {
			'payment.overpaid':
				'The customer has paid too much. What is too much stays on the invoice, and can be paid back or set off.',
			'payment.overpaid-supplier':
				'More is paid than the invoice is for. What is too much stays on the invoice, and can be paid back or set off.',
			'payment.loss-without-vat':
				'The invoice is from another program, so its VAT is not known. The whole amount is entered as a loss.'
		},
		undo: 'Undo',
		undoTitle: 'Undo the payment?',
		undoOne: (date: string, what: string) => `Undo ${date} ${what}`,
		undoLinked: 'The link is removed. The voucher stays as it is.',
		undoPreliminary: 'The voucher is preliminary and is removed. The invoice is unpaid again.',
		undoPosted: (voucher: string) =>
			`Voucher ${voucher} is posted and is corrected with a new one. The invoice is unpaid again.`,
		reason: 'Reason',
		undoAgency: 'The invoices are as they were before. It can then be entered again.',
		undone: 'The payment is undone',
		undoneBadge: 'Undone'
	},
	houseWork: {
		title: 'ROT and RUT',
		/* On the invoice */
		deduction: 'ROT or RUT deduction',
		none: 'No deduction',
		help: 'The customer pays the rest. The company asks the tax agency for the deduction once the customer has paid.',
		property: 'Property designation',
		propertyHelp: 'For a house, such as NYBY 1:1.',
		association: 'Number of the housing association',
		associationHelp: 'For a flat, instead of the property designation.',
		apartment: 'Flat number',
		buyers: 'Who gets the deduction',
		onlyCustomer: 'The customer gets all of the deduction.',
		addBuyer: 'Add a buyer',
		removeBuyer: (row: number) => `Remove buyer ${row}`,
		buyerName: (row: number) => `Buyer ${row}, name`,
		buyerNumber: (row: number) => `Personal number ${row}`,
		buyerAmount: (row: number) => `Deduction ${row}, SEK`,
		equalShare: 'An equal share',
		cost: 'For',
		costs: { labour: 'Labour', material: 'Material', other: 'Other' },
		work: 'Kind of work',
		hours: 'Hours',
		hoursOf: (hours: string) => `${hours} hours`,
		deductionOf: (percent: number, labour: string) =>
			`Tax reduction, ${percent}% of labour for ${labour}`,
		remarks: {
			'house-work.over-limit':
				"One of the buyers gets more than the year's limit on the invoices issued here. What the buyer has got through other companies is not known.",
			'house-work.credited-after-claim':
				'The tax agency has been asked for the deduction already. What is credited may have to be paid back to it.'
		},
		/* Afterwards */
		status: {
			deduction: 'Deduction on the invoice',
			credited: 'Credited',
			claimed: 'Asked for',
			received: 'Paid by the tax agency',
			refused: 'Refused, paid by the customer',
			open: 'Owed by the tax agency'
		},
		showClaims: 'Ask for payment',
		payBack: 'Enter a repayment to the tax agency',
		refusedRemark:
			'What the tax agency does not pay the customer owes, and the invoice is open again.',
		decision: {
			title: (name: string) => `The tax agency's decision on ${name}`,
			help: 'Write what the tax agency paid of each invoice.',
			before: 'Asked for',
			amount: 'Paid',
			saved: 'The decision is entered'
		},
		repaid: {
			title: (number: string) => `Repayment of invoice ${number}`,
			help: 'What the company has paid back to the tax agency, or what was taken from another payment.',
			before: 'Paid before',
			amount: 'Paid back',
			saved: 'The repayment is entered'
		},
		/* The requests */
		pageHelp:
			"When the customer has paid their part, the tax agency can be asked for the deduction. Make a request, get the file and hand it in with the tax agency's e-service for ROT and RUT.",
		claimable: 'To ask for',
		nothingClaimable: 'There is nothing to ask for. Invoices come here once the customer has paid.',
		paidIn: (kind: string, year: number) => `${kind}, paid in ${year}.`,
		noLater: (date: string) => `The tax agency has to have the request by ${date}.`,
		tooLate: (date: string) => `The last day was ${date}.`,
		paidOn: 'Paid on',
		othersWorked: 'Others in the work',
		subcontractor: 'Subcontractor',
		staffing: 'Hired staff',
		buyerCount: (count: number) => `(${count} buyers)`,
		toAskFor: 'To ask for',
		claimName: 'Name of the request',
		makeClaim: (amount: string) => `Make a request for SEK ${amount}`,
		made: (name: string) => `${name} is made. Get the file and hand it in at the tax agency.`,
		claims: 'Requests',
		noClaims: 'Nothing has been asked for yet.',
		paidYear: 'Year paid',
		buyersShort: 'Buyers',
		buyer: 'Buyer',
		place: 'Home',
		paidOfIt: 'Paid of it',
		claimed: 'Asked for',
		received: 'Paid',
		states: { made: 'Made', decided: 'Decided' },
		file: 'Get the file',
		enterDecision: 'Enter the decision',
		undoDecision: 'Take back the decision',
		removed: 'The request is removed',
		removeBody:
			'Do it only if the file has not been handed in. The invoices can then be asked for again.',
		madeBy: (when: string, who: string) => `Made ${when}${who ? ` by ${who}` : ''}.`
	},
	openItems: {
		receivables: 'Accounts receivable',
		payables: 'Accounts payable',
		date: 'On',
		byAge: 'By age',
		ages: ['Not due', '1–30 days', '31–60', '61–90', 'Over 90'],
		sum: 'Sum',
		items: 'Open items',
		overdue: 'Days late',
		compared: 'Compared with the books',
		openInvoices: 'Open invoices',
		notInBooks: 'Of that not in the books, since it is not paid',
		nothing: 'Nothing was open that day.',
		differsTitle: (amount: string) => `It differs ${amount} from the books`,
		differs:
			'Something is entered directly on the account without belonging to an invoice, or an older invoice is not entered here.'
	},
	cashMethod: {
		whenPaid: 'Entered when it is paid',
		title: 'Unpaid invoices of the year',
		intro:
			'With the cash method an invoice is entered in the books when it is paid. What is not paid on the last day of the fiscal year is entered on that day, with its VAT. Do it before the result of the year is worked out.',
		year: 'Fiscal year',
		stillDue: (date: string) => `What was not paid on ${date} is not in the books`,
		dueBody:
			'Once the period is posted it is too late: the invoices are then entered when they are paid, in the wrong year.',
		dueLink: 'Enter the unpaid invoices of the year',
		customers: 'Invoices to customers',
		suppliers: 'Invoices from suppliers',
		open: 'Open',
		value: 'To enter',
		nothing: (date: string) => `All that was not paid on ${date} is in the books.`,
		notCash: 'The company has the invoice method that year.',
		notEnded: (date: string) =>
			`The year ends on ${date}. This is what is not paid so far; it is entered when the year has ended.`,
		posted: (date: string) =>
			`${date} is posted, so nothing more can be entered on it. The invoices are entered when they are paid.`,
		enter: 'Enter what is not paid',
		enterHelp:
			'There will be a voucher for the invoices to customers and one for those from suppliers. They are not posted until the period is.',
		entered: 'The unpaid invoices are entered',
		made: 'Vouchers made',
		count: 'Invoices',
		takeBack: 'Take back',
		takeBackOne: (of: string, total: string) => `Take back ${of}, ${total}`,
		takeBackTitle: 'Take the voucher back?',
		takeBackBody:
			'The voucher is removed, and the invoices are no longer in the books. They can be entered again.',
		takenBack: 'The voucher is taken back'
	},
	euSales: {
		title: 'Sales to the EU',
		intro:
			'For the recapitulative statement: what has been invoiced to businesses in other EU countries, by VAT number. Credit notes are deducted. The file for the tax agency is not made here.',
		goods: 'Goods',
		services: 'Services',
		noNumber: 'Missing',
		nothing: 'Nothing was invoiced to other EU countries in the period.'
	},
	invoiceSettings: {
		link: 'Address, bankgiro, logotype, number formats and accounts for invoices',
		title: 'Invoice settings',
		intro:
			"What is written on the invoices, and how they are entered in the books. The company's name and organisation number are changed under",
		saved: 'The invoice settings are saved',
		companyTitle: 'The company on the invoice',
		seat: 'Seat',
		seatHelp: 'Where the board has its seat. Required for a limited company.',
		website: 'Website',
		fTax: 'Write “Godkänd för F-skatt” (approved for F-tax) on the invoices',
		paymentTitle: 'Payment',
		roundTotal: 'Round to whole kronor',
		text: 'Text at the bottom of every invoice',
		lateTitle: 'Late payment interest and reminders',
		lateHelp:
			'This stands on the invoices, and holds for those issued from now on. An older invoice keeps what it says.',
		lateInterest: 'Late payment interest',
		lateWays: {
			law: 'By law: the reference rate plus 8 percentage points',
			agreed: 'An agreed rate',
			none: 'None'
		},
		lateRate: 'Rate, % a year',
		reminderFee: (currency: string) => `Reminder fee, ${currency}`,
		reminderFeeHelp:
			'At most SEK 60. It has to be agreed with the customer before the debt arises. Empty: no fee.',
		lateCompensation:
			'Ask for compensation for late payment in reminders to businesses and public bodies',
		lateCompensationHelp:
			'Swedish law gives SEK 450 an invoice when a business or a public body pays late. It takes no agreement, and the invoices say it. No reminder fee is charged besides the compensation, and private persons are not concerned.',
		reminderDays: 'Days to pay after a reminder',
		rates: 'Reference rate of the central bank',
		ratesHelp: (known: string) =>
			`It changes on 1 January and 1 July. The program knows ${known}. Add one that is missing.`,
		rateFrom: 'From',
		rate: 'Percent',
		rateAdd: 'Add a reference rate',
		rateRemove: (from: string) => `Remove the reference rate ${from}`.trim(),
		methodTitle: 'Accounting method',
		methodHelp:
			'With the invoice method an invoice is entered in the books when it is issued or comes. With the cash method it is entered when it is paid, and what is not paid at the end of the fiscal year is entered then. The cash method is for those with a normal turnover of at most 3 million kronor a year.',
		methodChange:
			'The method is changed when a fiscal year begins. One who reports VAT already applies to the tax agency for the change.',
		methodBefore: (from: string) => `Before ${from} it is the invoice method.`,
		methodOnly: 'It is the invoice method.',
		methodFrom: 'From the fiscal year that begins',
		method: 'Method',
		methods: { invoice: 'The invoice method', cash: 'The cash method' },
		methodAdd: 'Change the method',
		methodRemove: (from: string) => `Remove the change ${from}`.trim(),
		numbersTitle: 'Numbers',
		numbersHelp:
			'Write what the number is to look like. The running number has to be there and never starts over. These are the variables; those after the running number are only for invoices.',
		variables: {
			nr: 'running number; {nr:4} is filled out to four digits',
			år: 'year, {år2} its last two digits',
			månad: 'month; also {dag}, {vecka} and {kvartal}',
			räkenskapsår: 'fiscal year',
			typ: 'F for an invoice and K for a credit note',
			kund: 'customer number'
		},
		format: 'Format',
		first: 'First number',
		example: (numbers: string) => `Becomes ${numbers} …`,
		invoiceNumbers: 'Invoices',
		customerNumbers: 'Customers',
		supplierNumbers: 'Suppliers',
		articleNumbers: 'Articles',
		accountsTitle: 'Voucher series and accounts',
		accountsHelp: 'Leave an account empty for the one in brackets.',
		invoiceSeries: 'Series for invoices',
		paymentSeries: 'Series for payments',
		supplierInvoiceSeries: 'Series for invoices from suppliers',
		logo: 'Logotype',
		logoAlt: 'The logotype on the invoices',
		logoHelp: 'PNG or JPEG of 1 MB at most. It is saved at once.',
		logoRemove: 'Remove the logotype',
		logoSaved: 'The logotype is saved',
		logoRemoved: 'The logotype is removed'
	},
	mail: {
		pdf: 'PDF',
		pdfMaking: 'Making the PDF …',
		pdfReady: 'The PDF is ready.',
		pdfOpen: 'Open the PDF',
		pdfBlocked: 'The browser did not open the PDF in a new tab. Open it with the link.',
		pdfUnavailable: 'The server cannot make PDFs: the program Typst is not there.',
		send: 'Send …',
		sendTitle: 'Send by e-mail',
		sendBody: (report: string) =>
			`${report} is sent as a PDF from the company's mail account. What is sent is listed under Sent.`,
		to: 'To',
		toHelp: 'One or more addresses, separated by commas.',
		subject: 'Subject',
		text: 'Message',
		attachment: 'Attachment',
		sendNow: 'Send',
		sent: (to: string) => `Sent to ${to}.`,
		defaultSubject: (report: string, period: string, company: string) =>
			`${report} ${period} – ${company}`,
		defaultText: (report: string, period: string) => `Hello,\n\nAttached: ${report}, ${period}.\n`,
		noAccount: 'The company has no mail account. It is set up under Settings.',
		toSettings: 'To the settings',
		serverSaid: (reply: string) => `The mail server said: ${reply}`,
		accountTitle: 'E-mail',
		accountHelp:
			"Reports are sent from the company's own mail account. The password is stored encrypted and never shown again.",
		serverAccountTitle: "The server's mail account",
		serverAccountHelp:
			"The server's account only sends links to new users. The companies send from their own accounts.",
		noAccountYet: 'No mail account is set up.',
		setUp: 'Set up e-mail',
		host: 'Server (SMTP)',
		hostHelp: 'For example smtp.example.com.',
		port: 'Port',
		security: 'Encryption',
		securities: {
			starttls: 'STARTTLS (usually port 587)',
			tls: 'TLS from the start (usually port 465)'
		},
		username: 'Account',
		usernameHelp: 'Left empty if the server asks for no login.',
		password: 'Password',
		passwordKept:
			'A password is stored. Leave the field empty to keep it, as long as the server and the account stay the same.',
		removePassword: 'Remove the stored password',
		fromName: 'Sender name',
		fromAddress: 'Sender address',
		replyTo: 'Reply-to address',
		signature: 'Signature',
		signatureHelp: 'Ends every message.',
		noLogin: 'No login',
		passwordSet: 'Stored',
		passwordNotSet: 'None',
		updated: (when: string, who: string) => `Changed ${when} by ${who}.`,
		removeAccount: 'Remove the account',
		removeTitle: 'Remove the mail account?',
		removeBody:
			'Nothing can be sent until another account is set up. The log of what was sent stays.',
		saved: 'The mail account is saved.',
		removed: 'The mail account is removed.',
		testTitle: 'Try the account',
		testHelp: 'A short message is sent to the address, and what the mail server says is shown.',
		testTo: 'To',
		testNow: 'Send a test message',
		testSent: (to: string) => `The test message is sent to ${to}.`,
		readOnly: "Only the company's administrator can change the mail account.",
		sentTitle: 'Sent',
		sentHelp:
			"Everything sent from the company's mail account: when, by whom, to whom and with which attachments. The files are not kept; a report can be made again from the books.",
		serverSentHelp: "What has been sent from the server's mail account.",
		nothingSent: 'Nothing has been sent yet.',
		at: 'Time',
		sender: 'By',
		recipients: 'To',
		attachments: 'Attachments',
		outcome: 'Outcome',
		kinds: { message: 'Message', test: 'Test', invitation: 'Invitation' },
		delivered: 'Sent',
		notDelivered: 'Not sent',
		checksum: (sha256: string) => `SHA-256 ${sha256}`,
		more: 'Show more'
	},
	common: {
		save: 'Save',
		cancel: 'Cancel',
		close: 'Close',
		remove: 'Remove',
		add: 'Add',
		edit: 'Change',
		search: 'Search',
		yes: 'Yes',
		no: 'No',
		comingSoon: 'This view is built in the next step.',
		debit: 'Debit',
		credit: 'Credit',
		account: 'Account',
		name: 'Name',
		date: 'Date',
		text: 'Text',
		amount: 'Amount',
		balance: 'Balance',
		difference: 'Difference'
	},
	showcase: {
		title: 'Components',
		intro:
			'The parts of the design system, as they look in this theme and this language. Change both at the top right.',
		colours: 'Colours',
		typography: 'Typography',
		buttons: 'Buttons',
		forms: 'Forms',
		feedback: 'Messages',
		overlays: 'Dialogs and menus',
		tables: 'Tables',
		navigation: 'Navigation',
		keyboard: 'Keys',
		sampleHeading: 'Voucher A 12',
		sampleBody:
			'Rent for January, posted 2026-01-31. Figures are set in tabular digits so that columns line up: 12 000,00 and 1 150,50.',
		sampleHelp: 'Help text below a field.',
		sampleError: 'Debit and credit are not equal.',
		samplePlaceholder: 'Type here …',
		sampleToast: 'The voucher was saved.',
		sampleDialogTitle: 'Post through 2026-01-31?',
		sampleDialogBody: 'Three vouchers are posted. This cannot be undone.',
		primary: 'Primary',
		secondary: 'Secondary',
		outline: 'Outline',
		ghost: 'Ghost',
		destructive: 'Destructive',
		link: 'Link',
		disabled: 'Disabled',
		openDialog: 'Open a dialog',
		openMenu: 'Open a menu',
		showToast: 'Show a message',
		tooltip: 'An explanation shown on focus or hover',
		posted: 'Posted',
		draft: 'Draft',
		locked: 'Locked period',
		infoTitle: 'Good to know',
		infoBody: 'A posted voucher cannot be changed, only corrected.',
		errorTitle: 'That did not work',
		heading: 'Heading',
		body: 'Body text',
		small: 'Small text',
		tabOne: 'Lines',
		tabTwo: 'History',
		tabTwoBody: "The voucher's history is shown here.",
		series: 'Series',
		seriesA: 'A – Vouchers',
		seriesB: 'B – Bank',
		placeholderAccount: 'Heading account',
		hidden: 'Hidden account',
		sumRow: 'Total'
	},
	errors: {
		unknown: 'Something went wrong.',
		network: 'The server does not answer. Check that GnuCash SE is running.',
		'request.invalid': 'The request could not be read.',
		'request.host': 'The request is not addressed to this server.',
		'request.origin': "The request does not come from GnuCash SE's own page.",
		'request.other-user':
			'The program is run by another user of this computer, and lets in that user only.',
		'request.length-required': 'The size of the file is missing from the request.',
		'request.too-large': 'What was sent is too large.',
		'request.media-type': 'The server only takes JSON.',
		'cursor.invalid': 'The list has changed; start again from the beginning.',
		'auth.required': 'You are not signed in.',
		'auth.forbidden': 'Your role does not allow this.',
		'auth.credentials-invalid': 'The user name or the password is not right.',
		'auth.proxy-no-user':
			"You are signed in at the server's sign-in, but you have no user here. Ask an administrator to add you.",
		'auth.proxy-disabled': 'Your user is disabled. Contact an administrator.',
		'auth.throttled': 'Too many tries have failed. Wait a while and try again.',
		'device.unknown':
			'No program is waiting with that code. A code is good for ten minutes and can be used once.',
		'device.denied': 'The program was not signed in.',
		'device.too-many': 'Too many programs are waiting to be signed in. Try again in a while.',
		'device.slow-down': 'The program asks too often.',
		'device.name-invalid': 'The name of the program is plain characters, 64 at most.',
		'auth.busy': 'Many are signing in right now. Try again in a moment.',
		'auth.second-factor-required': 'A code from the authenticator app is needed.',
		'auth.second-factor-invalid':
			'The code is not right. Wait for the next code in the app and try again.',
		'two-factor.already-on': 'Two-step verification is on already.',
		'two-factor.setup-expired':
			'It took too long, or another key has been asked for. Begin again from the start.',
		'two-factor.code-incorrect':
			'The code is not right. Wait for the next code in the app and try again.',
		'two-factor.not-on': 'Two-step verification is not on.',
		'two-factor.required':
			'The organisation asks for two-step verification. It cannot be turned off.',
		'two-factor.enrolment-required':
			'Turn two-step verification on first. The organisation asks for it.',
		'link.invalid': 'The link is no longer good. Ask an administrator for a new one.',
		'sign-in-service.not-found': 'There is no such sign-in service.',
		'sign-in-service.exists': 'There is a sign-in service with that short name already.',
		'sign-in-service.limit': 'No more sign-in services can be added.',
		'sign-in-service.invalid': 'What was entered about the sign-in service was not accepted.',
		'sign-in-service.secret-required':
			'With another issuer the client secret has to be given again.',
		'sign-in-service.unreachable':
			'The server could not read the description of the service at the address of the issuer. Check the address.',
		'identity.not-found': 'The user is not linked to that sign-in service.',
		'password.unacceptable': 'A password is at least 12 characters.',
		'password.incorrect': 'That is not your current password.',
		'session.not-found': 'The session is no longer there.',
		'idempotency.key-missing': 'The request lacks the key that makes it safe to repeat.',
		'user.not-found': 'There is no such user.',
		'user.exists': 'The user name is taken. A user name is never used again.',
		'user.name-invalid':
			'A user name is 3–64 characters: a–z, 0–9, full stop, underscore, @ and hyphen.',
		'user.email-invalid': 'The e-mail address is not one: name@domain.',
		'user.disabled': 'The user is disabled.',
		'user.last-administrator':
			'The last administrator cannot be disabled or made an ordinary user.',
		'member.not-found': 'The user has no role in the company.',
		'user.guest':
			"The user is a guest here. The account is looked after by the guest's own organisation: name, e-mail address, password and disabling are changed there.",
		'user.server-owner':
			'The user looks after the server. That account is changed only by the user, or on the server with gcse-gateway.',
		'user.home':
			'The account of the user belongs to this organisation. An account is never removed, it is disabled.',
		'organisation.not-found': 'There is no such organisation.',
		'organisation.member': 'You are in the organisation already.',
		'organisation.suspended':
			'The organisation has been shut by whoever looks after the server. Nothing in it can be reached.',
		'organisation.name-invalid': 'The name of the organisation is 1–200 characters.',
		'organisation.slug-invalid':
			'The short name is 2–40 characters: a–z, 0–9 and hyphen, beginning and ending with a letter or a digit.',
		'organisation.slug-taken': 'The short name is used by another organisation.',
		'quota.companies':
			"The organisation has as many companies as it may have. The server's owner can raise the limit.",
		'quota.users':
			"The organisation has as many users and invited as it may have. The server's owner can raise the limit.",
		'quota.storage': "The organisation's storage is full. The server's owner can raise the limit.",
		'quota.mail': 'The organisation has sent as much e-mail as it may in an hour. Try again later.',
		'quota.invalid': 'A limit is a whole number from 0, or empty for no limit.',
		'registration.limit': 'Too many registrations right now. Try again in a while.',
		'registration.invalid': 'The link has been used already, is too old or is wrong.',
		'registration.not-found': 'There is no such registration.',
		'registration.decided': 'The registration has been answered already.',
		'registration.mail-failed':
			"The message with the link could not be sent. Try again later, or get in touch with the server's owner.",
		'member.role-unknown': 'There is no such role.',
		'key.not-found': 'There is no such key.',
		'key.name-invalid': 'The key needs a name of at most 100 characters.',
		'key.expiry-invalid': 'The key has to be good until a time that is yet to come.',
		'key.limit': 'You have fifty keys already. Revoke one first.',
		'company.exists': 'The company is in the register already.',
		'company.storage-unknown': "Where the company's books are cannot be told.",
		'company.timezone-unknown': 'There is no such time zone.',
		'storage.missing': "The company's books cannot be read.",
		'storage.unreachable': 'The database server cannot be reached.',
		'session.ended': 'The session has ended. Sign in again.',
		'session.code-invalid': 'The code is no longer valid.',
		'session.csrf': 'The page has to be loaded again before anything can be changed.',
		'session.unavailable': 'This server does not take sign-ins from browsers.',
		'backup.invalid':
			'The file is not a whole backup: it is damaged, cut short or changed. Nothing was read in.',
		'backup.missing': 'The backup is no longer in the folder.',
		'backup.newer':
			'The backup was made with a newer version of GnuCash SE. Update the program and try again.',
		'backup.needs-postgres':
			'The books in the backup were kept on a database server, and this server has none to put them on.',
		'backup.tool-missing':
			'The programs of the database server that make and read backups are not installed on the server.',
		'backup.directory': 'The folder for backups cannot be written to.',
		'backup.failed': 'The backup could not be made.',
		'not-found': 'There is nothing at that address.',
		'method.not-allowed': 'That cannot be done with this address.',
		conflict: 'Someone else has changed this since you read it. The latest is shown now.',
		'precondition.required': 'The change has to start from a known version.',
		'idempotency.key-reused': 'The same key was used for another request.',
		'mail.host-invalid': 'The server is a host name or an IPv4 address.',
		'mail.port-invalid': 'The port is a number from 1 to 65535.',
		'mail.security-invalid':
			'The connection is encrypted with STARTTLS or with TLS from the start.',
		'mail.username-invalid': 'The account is at most 256 characters on one line.',
		'mail.password-invalid': 'The password is at most 1,024 characters on one line.',
		'mail.password-required': 'Type the password again when the server or the account changes.',
		'mail.name-invalid': 'The name is at most 200 characters on one line.',
		'mail.address-invalid':
			'Mail cannot be sent to that address: name@domain, without a name before it.',
		'mail.signature-invalid': 'The signature is at most 2,000 characters of text.',
		'mail.recipients-missing': 'Whom is the message to?',
		'mail.too-many-recipients': 'A message goes to at most 20 recipients.',
		'mail.subject-invalid': 'The subject is 1 to 200 characters on one line.',
		'mail.text-invalid': 'The text is at most 100,000 characters.',
		'mail.attachment-invalid': 'The attachment is not a report as a PDF in the same company.',
		'mail.too-large': 'The attachments are more than 20 MB together.',
		'mail.no-account': 'No mail account is set.',
		'mail.limit': 'As many messages as may be sent in an hour have been sent. Try again later.',
		'mail.private-host':
			"The mail server is on a private network, which the server's settings do not allow.",
		'mail.unreachable': 'The mail server could not be reached.',
		'mail.no-answer': 'The mail server did not answer in time.',
		'mail.tls-failed':
			'No encrypted connection could be made to the mail server, or its certificate is not trusted.',
		'mail.login-failed': 'The mail server did not take the account and the password.',
		'mail.refused': 'The mail server refused the message.',
		'mail.failed': 'The message could not be handed to the mail server.',
		'mail.password-unreadable':
			"The mail account's password cannot be read any more. Set it again.",
		'user.email-missing': 'The user has no e-mail address to send the link to.',
		'idempotency.in-progress': 'The same request is being carried out already.',
		'server.failed':
			'Something went wrong in the server, and it reads the books again now. See what there is in a moment, before you try again.',
		'reload-required': 'The server has to read the books again.',
		'server.busy': 'The server has too much to do right now. Try again shortly.',
		'server.unavailable': 'The server cannot answer right now. Try again in a moment.',
		'upstream.failed': "The company's books could not be reached. Try again in a moment.",
		'storage.failed': 'It could not be saved. Try again.',
		'storage.locked': 'The books are in use by another program.',
		'storage.exists': 'Something is stored there already.',
		'storage.not-found': 'The books are not where they should be.',
		'process.busy': 'The server is already working with a company.',
		'process.language-unknown': 'There is no such language.',
		'process.locale-missing': 'The server lacks the language.',
		'process.timezone-unknown': 'There is no such time zone.',
		'company.loading': 'The company is being loaded.',
		'company.too-many-open':
			'The server has as many companies open as it may have at once, and all of them are in use. This one is opened when another has been closed.',
		'company.unavailable':
			"The company's books cannot be opened right now. Whoever runs the server needs to look at it.",
		'company.interrupted':
			'The server was interrupted in the middle of the change. Whether it was made cannot be said: load the page again before you try again.',
		'company.not-found': 'The company is not here.',
		'company.name-missing': 'The company needs a name.',
		'company.name-differs': "The name is not the company's.",
		'company.lock-held': "Another program has the company's books open.",
		'company.currency-missing': 'The company needs a currency.',
		'company.deferral-unknown': 'There is no such deferral rule.',
		'company.vat-period-unknown':
			'VAT is reported by month, quarter or fiscal year, or not at all.',
		'company.vat-start-invalid':
			'VAT is reported from the first day of a month, in 1970 at the earliest.',
		'company.vat-start-fixed': 'A VAT return has been made, so the first day cannot be changed.',
		'company.vat-account-invalid':
			'The account cannot be used here: it is a heading, is kept in another currency, belongs to a box of the VAT return itself, or is not a balance sheet account.',
		'company.language-unknown': 'There is no such language.',
		'company.language-mismatch': "The server runs another language than the company's.",
		'company.not-gnucash-se': 'The books are not GnuCash SE books.',
		'company.legal-form-unknown': 'A company is a limited company or a sole trader here.',
		'account.not-found': 'There is no such account.',
		'account.number-taken': 'The account number is already in use.',
		'account.in-use': 'The account is in use and cannot be removed.',
		'account.has-children': 'The account has accounts below it and cannot be removed.',
		'account.name-missing': 'The account needs a name.',
		'account.type-unknown': 'There is no such account type.',
		'account.parent-not-found': 'The account above does not exist.',
		'account.parent-invalid': 'The account cannot be placed under that account.',
		'account.in-template': 'A voucher template uses the account.',
		'account.vat-box-unknown': 'There is no such box of the VAT return for an account.',
		'account.reporting-code-invalid':
			'A reporting code is letters and digits, or a pair such as 7411/7510. There is one space between two codes.',
		'vat.nothing-chosen': 'No account was chosen.',
		'vat.period-not-found': 'VAT is not reported for that period here.',
		'vat.return-not-found': 'There is no such VAT return.',
		'vat.period-not-ended': 'The period has not ended.',
		'vat.unchanged': 'The period has been reported, and nothing has changed since.',
		'vat.moved-not-posted':
			'A voucher that belongs to the period but has another date is not posted. Post it first.',
		'vat.posting-refused': 'The period cannot be posted.',
		'vat.settlement-account-missing':
			'There is no account that the VAT can be moved to. Choose one in the settings or add account 2650.',
		'vat.rounding-account-missing':
			'There is no account that the rounding can go to. Choose one in the settings or add account 3740.',
		'vat.currency-not-sek': 'The company does not keep its books in Swedish kronor.',
		'vat.organisation-number-missing':
			'The organisation number is missing or does not have ten digits. Enter it in the settings.',
		'vat.check-failed': 'The return does not pass the checks of the Swedish Tax Agency.',
		'vat.suggestions-missing': 'The server has no suggestions for the boxes of the VAT return.',
		'sru.no-form': 'The company has no tax form here. Say what kind of company it is first.',
		'sru.suggestions-missing': 'The server has no table of reporting codes for the tax form.',
		'sru.nothing-chosen': 'No account was chosen.',
		'sru.stopped': 'The files cannot be made as it is. See what stops them.',
		'sru.unchanged': 'The last files of the year already say what the books say.',
		'sru-filing.not-found': 'There are no such files.',
		'system-documentation.changed':
			'The documentation has changed since it was shown. Read it again and try again.',
		'system-documentation.unchanged':
			'The documentation says the same as the version that was kept last.',
		'system-documentation.not-found': 'There is no such version of the system documentation.',
		'system-documentation.note-too-long': 'A note of the company’s own is at most 4000 characters.',
		'system-documentation.note-invalid':
			'A note of the company’s own is plain text, without control characters.',
		'system-documentation.too-large': 'The system documentation is too large to be kept.',
		'system-documentation.unavailable': 'The server lacks the texts of the system documentation.',
		'system-documentation.unreadable': 'The version that was kept cannot be read.',
		'sru-file.not-found': 'The files are INFO.SRU and BLANKETTER.SRU.',
		'report-layout.unknown': 'There is no such layout of the reports.',
		'report-layout.invalid': 'The layout of the reports cannot be used.',
		'report-layout.missing': 'The server has no layouts of the reports.',
		'report.too-large': 'The report is too large to be made in one piece. Choose a shorter period.',
		'pdf.unavailable': 'The server cannot make PDFs: Typst is not installed.',
		'pdf.failed': 'The report could not be made into a PDF.',
		'pdf.too-slow': 'The report took too long to make. Choose a shorter period.',
		'chart.not-empty':
			'The company already has accounts. A chart is read into an empty chart of accounts only.',
		'chart.template-unknown': 'There is no such chart of accounts to read.',
		'chart.template-unreadable': 'The file of the chart cannot be read on the server.',
		'chart.template-invalid': 'The file of the chart holds something that cannot be read.',
		'chart-edition.day-invalid':
			'The chart of accounts is changed from the first day of a fiscal year.',
		'chart-edition.year-closed': 'The fiscal year is closed. Choose a year that is not closed.',
		'chart-edition.day-before-edition':
			'The chart of accounts has already been changed from that day or a later one. The next change has to be from a later day.',
		'chart-edition.name-not-in-plan':
			'An account that was chosen for a new name has no new name in the plan. Read the plan again.',
		'chart-edition.replacement-not-in-plan':
			'An account that was chosen to be replaced is not among those that can be. Read the plan again.',
		'chart-edition.replacement-invalid':
			'The account to replace with cannot be used. Choose an account that is there after the change, that is no heading and that is of the same kind (balance sheet or result).',
		'chart-edition.replacement-vat':
			'The balance cannot be moved, because the accounts belong to different boxes of the VAT return and the amount would be counted as VAT. Leave the replacement empty and move the balance by hand.',
		'chart-edition.names-too-long':
			'The names that the account has had are too long to be kept. Let the account keep its name.',
		'chart-edition.replacement-currency':
			"An account in another currency than the company's cannot be replaced here.",
		'chart-edition.balances-posted':
			'The day of the change is posted already, so balances cannot be moved on it. Change without replacements for accounts with a balance, or choose a later year.',
		'chart-edition.failed': 'The chart of accounts could not be changed. Nothing was changed.',
		'documents.unavailable': 'The company has no place for documents on the server.',
		'document.not-found': 'There is no such document.',
		'document.name-missing': 'The document needs a name.',
		'document.file-missing': 'The file did not get into place. Try uploading it again.',
		'document.file-unreadable': 'The file cannot be read, or is not what it was.',
		'document.linked': 'The document is on the voucher already.',
		'document.not-linked': 'The document is not on that voucher.',
		'document.posted':
			'The document belongs to a posted voucher and is kept with it. It can be struck out there.',
		'document.not-posted': 'The voucher is not posted. Take the document off it instead.',
		'document.struck': 'The document is struck out there already.',
		'document.of-import': 'The file belongs to a SIE import and is kept with it.',
		'document.of-invoice': 'The file is the PDF of an invoice and is kept with it.',
		'document.of-bank-statement':
			'The file is a bank statement that was read in, and it is kept with it.',
		'sie.encoding-unknown': 'There is no such character set to choose.',
		'sie.kind-unknown': "A SIE file is read as the company's books or as vouchers.",
		'sie.stopped': 'The file cannot be imported as it is. Check it again to see why.',
		'sie.not-confirmed': 'There is something in the file to confirm before it is imported.',
		'sie.import-failed': 'The import could not be carried out. Nothing was changed.',
		'sie-export.type-unknown': 'A SIE file is of type 1, 2, 3 or 4.',
		'sie-export.currency':
			'A SIE file has amounts with two decimals, and the currency of the company has more.',
		'sie-export.account-number':
			'An account that the file would hold has a number that is not digits only. A SIE file cannot hold it. Change the number of the account and try again.',
		'presence.not-found':
			'The server no longer knows that this window is open. It is put right by itself when the connection is back.',
		'sie.chart-missing':
			'The server has no chart of accounts to take the types of the accounts from.',
		'document.reason-missing': 'Say why the document is the wrong one.',
		'template.not-found': 'There is no such voucher template.',
		'template.name-missing': 'The template needs a name.',
		'template.name-invalid':
			'The name is at most 60 characters, on one line and without a space first or last.',
		'template.name-taken': 'There is already a template with that name.',
		'template.too-many': 'The company already has as many templates as it can have.',
		'template.too-few-lines': 'A template needs at least two lines.',
		'template.too-many-lines': 'A template has at most 40 lines.',
		'template.share-invalid': 'The line is to have a fixed amount, a percentage or the rest.',
		'template.side-invalid': 'The line is to be on the debit or the credit side.',
		'template.value-invalid': 'The value is to be a number above zero (a percentage at most 1000).',
		'template.rest-line': 'Exactly one line is to take the rest.',
		'template.too-large': 'The template holds more text than there is room for.',
		'template.refused': 'The template could not be saved.',
		'voucher.not-found': 'There is no such voucher.',
		'voucher.number-invalid': 'A voucher number is a series and a number, or a number alone.',
		'voucher.unbalanced': 'Debit and credit are not equal.',
		'voucher.objects-invalid': 'An object on a line has a number or a code that cannot be used.',
		'voucher.too-few-lines': 'A voucher needs at least two lines.',
		'voucher.zero-line': 'A line has no amount.',
		'voucher.of-vat-return':
			'The voucher moves the VAT of a period that has been reported. It is posted as it is and can be corrected after that.',
		'voucher.vat-period-not-reported':
			'VAT has not been reported for that period. The date of the voucher settles it.',
		'voucher.heading-account': 'Nothing can be entered on a heading account.',
		'voucher.unknown-series': 'There is no such voucher series.',
		'voucher.posted': 'The voucher is posted and cannot be changed, only corrected.',
		'voucher.voided': 'The voucher is voided. Nothing can be done with it.',
		'voucher.not-posted': 'Only a posted voucher can be corrected.',
		'voucher.already-corrected': 'The voucher has already been corrected.',
		'voucher.date-locked': 'The date is in a period that is already posted.',
		'voucher.refused': 'The voucher was not accepted.',
		'voucher.foreign-amount-missing': "The amount in the account's currency is missing.",
		'voucher.foreign-amount-unexpected':
			"The account is in the company's currency; no other amount is needed.",
		'voucher.foreign-amount-sign': 'The amounts in the two currencies have different signs.',
		'series.exists': 'The series already exists.',
		'series.not-found': 'There is no such series.',
		'series.code-invalid': "The series' code is at most eight letters and digits.",
		'series.period-type-unknown': 'There is no such way of numbering.',
		'lock.refused': 'Posting did not go through.',
		'correction.refused': 'The correction did not go through.',
		'fiscal-year.refused': 'The fiscal year was not accepted.',
		'fiscal-year.not-found': 'There is no such fiscal year.',
		'fiscal-year.start-invalid': 'The first day of the fiscal year is not a date.',
		'result.nothing-to-enter': 'There is no result to carry over.',
		'result.account-invalid': "The account cannot be used for the year's result.",
		'date.invalid': 'The date is not a date.',
		'amount.invalid': 'The amount is not a number.',
		'amount.too-many-decimals': 'The amount has too many decimals.',
		'account.in-bank': 'The account belongs to a bank account under Bank.',
		'account.in-invoicing':
			'The invoicing uses the account: in its settings, on a supplier or on an article.',
		'address.country-invalid': 'A country is written with two letters, such as SE or DE.',
		'article.name-missing': 'The article needs a name.',
		'article.not-found': 'There is no such article.',
		'article.number-taken': 'Another article has that number.',
		'customer.in-use': 'The customer has invoices and cannot be removed. Hide it instead.',
		'customer.name-missing': 'The customer needs a name.',
		'customer.not-found': 'There is no such customer.',
		'customer.number-taken': 'Another customer has that number.',
		'email.invalid': 'That is not an e-mail address.',
		'house-work.amount-invalid': 'The deduction is in whole kronor.',
		'house-work.association-invalid': 'This is not the number of a housing association.',
		'house-work.buyer-is-seller': 'Work for oneself gives no deduction.',
		'house-work.buyer-name-missing': 'The name of the buyer is missing.',
		'house-work.buyer-twice': 'The same person is there twice.',
		'house-work.claim-decided': 'The decision of the tax agency has been entered already.',
		'house-work.claim-not-found': 'There is no such request.',
		'house-work.currency': 'With ROT or RUT the invoice is in kronor.',
		'house-work.hours-missing': 'Write how many hours the work took.',
		'house-work.seller-number-invalid':
			'The organisation number of the company does not have the right check digit. It is changed in the settings.',
		'house-work.name-too-long': 'The name of the request has at most 16 characters.',
		'house-work.no-invoices': 'Choose at least one invoice.',
		'house-work.no-labour': 'No line is for labour, and only labour gives a deduction.',
		'house-work.no-rate': 'It is not known what the deduction was on that day.',
		'house-work.not-claimable':
			'There is nothing to ask for of one of the invoices. Read the page again.',
		'house-work.not-person': 'Only a private person can get a ROT or RUT deduction.',
		'house-work.personal-number-invalid': 'This is not a personal identity number.',
		'house-work.personal-number-missing':
			'The personal identity number of the one who gets the deduction is missing.',
		'house-work.property-and-flat': 'Write either the property or the flat.',
		'house-work.property-missing':
			'Write the property designation, or the numbers of the association and the flat.',
		'house-work.too-many': 'The invoices have more than 100 buyers. Make several requests.',
		'house-work.too-much': 'The buyers get more than the labour gives in deduction.',
		'house-work.work-missing': 'Choose the kind of work.',
		'house-work.work-other-kind': 'The work does not go with the chosen deduction.',
		'house-work.work-unknown': 'There is no such kind of work.',
		'invoice.account-missing':
			'The account for this line is not in the chart. Choose another in the invoice settings.',
		'invoice.buyer-vat-missing': 'The VAT number of the buyer is needed for this VAT.',
		'invoice.buyer-vat-wrong': 'The VAT number of the buyer does not go with this VAT.',
		'invoice.credited-too-much': 'That is more than what is left to credit of the line.',
		'invoice.credits-missing': 'A credit note has to say which invoice it credits.',
		'invoice.customer-address-missing': 'The address of the customer is missing.',
		'invoice.customer-missing': 'Choose a customer.',
		'invoice.delivery-invalid':
			'The first day of the delivery needs a last day that is not before it.',
		'invoice.discount-invalid': 'The discount is from 0 to 100 percent.',
		'invoice.due-before-date': 'It is due before the date of the invoice.',
		'invoice.existing': 'The invoice was issued by another program, and its PDF is there.',
		'invoice.is-credit': 'That cannot be done with a credit note.',
		'invoice.issued': 'The invoice has been issued and cannot be changed. Make a credit note.',
		'invoice.no-lines': 'The invoice has no lines.',
		'invoice.no-such-line': 'There is no such line on the invoice.',
		'invoice.not-found': 'There is no such invoice.',
		'invoice.not-issued': 'The invoice is a draft.',
		'invoice.nothing-left': 'All of the invoice has been credited already.',
		'invoice.number-missing': 'The number of the invoice is missing.',
		'invoice.number-taken': 'Another invoice has that number.',
		'invoice.open-invalid': 'What is left to pay is more than zero and at most the total.',
		'invoice.price-missing': 'The price is missing.',
		'invoice.prices-with-vat': 'Prices with VAT are only for private persons.',
		'invoice.quantity-missing': 'The quantity is missing.',
		'invoice.rate-invalid': 'The rate has to be more than 0 and at most 10,000.',
		'invoice.rate-missing': 'Say what the currency is worth in kronor.',
		'invoice.reminded': 'The customer has been reminded of the invoice.',
		'invoice.seat-missing':
			'A limited company has to say where it has its seat. Enter it in the invoice settings.',
		'invoice.seller-address-missing':
			'The address of the company is missing in the invoice settings.',
		'invoice.seller-name-missing': 'The name of the company is missing.',
		'invoice.seller-number-missing': 'The organisation number of the company is missing.',
		'invoice.seller-vat-missing':
			'The VAT number of the company is missing in the invoice settings.',
		'invoice.text-missing': 'The line has no text.',
		'invoice.too-large': 'The amount is too large.',
		'invoice.total-negative': 'The total is less than zero. Make a credit note.',
		'invoice.total-zero': 'The total is zero.',
		'invoice.value-missing': 'Say what the amount is in the books, in kronor.',
		'invoice.vat-missing': 'Choose the VAT of the line.',
		'voucher.of-invoice': 'The voucher goes with an invoice. Make a credit note instead.',
		'late-interest.rate-invalid': 'The rate has to be more than 0 and at most 100 %.',
		'reference-rate.day-invalid': 'The reference rate changes on 1 January and 1 July.',
		'reference-rate.twice': 'The same half year is there twice.',
		'reminder.before-last': 'There is a reminder with a later date.',
		'reminder.fee-too-high': 'A reminder fee may be at most SEK 60.',
		'reminder.fee-with-compensation':
			'A reminder fee may not be charged besides the compensation for late payment.',
		'reminder.compensation-consumer':
			'Compensation for late payment may only be asked of businesses and public bodies, not of private persons.',
		'reminder.compensation-currency':
			'The compensation for late payment is in kronor, and can only be asked for an invoice in kronor.',
		'reminder.compensation-twice':
			'The compensation for late payment has been asked for in an earlier reminder.',
		'reminder.not-found': 'There is no such reminder.',
		'reminder.not-last': 'There is a later reminder.',
		'reminder.not-overdue': 'The invoice is not overdue on that day.',
		'reminder.nothing-open': 'The invoice is paid.',
		'reminder.sent': 'The reminder has been sent and cannot be removed.',
		'payment.amount-missing': 'Enter how much was paid, in the currency of the company.',
		'payment.amount-zero': 'Nothing is paid. A credit note is offset against an invoice.',
		'payment.difference':
			'The amount does not agree with the invoices, the interest and the charge.',
		'payment.invoice-twice': 'The same invoice is there twice.',
		'payment.is-undone': 'What takes a payment back cannot be taken back. Enter the payment again.',
		'payment.no-parts': 'Choose which invoice it is for.',
		'payment.not-found': 'There is no such payment.',
		'payment.nothing-open': 'Nothing is left to settle of the invoice.',
		'payment.offset-unbalanced':
			'As much has to be settled of the credit notes as of the invoices.',
		'payment.part-invalid': 'No more can be given back than was paid too much.',
		'payment.part-too-large': 'That is more than what is open of the invoice.',
		'payment.several-currencies': 'What is offset has to be in one currency.',
		'payment.several-customers': 'The invoices are of different customers or suppliers.',
		'payment.undone': 'The payment has been taken back already.',
		'payment.voucher-differs':
			'What the voucher has on the account of receivables or payables does not agree with the invoices.',
		'payment.voucher-of-invoice': 'The voucher goes with an invoice already.',
		'invoice.settled': 'The invoice has payments. Take them back first.',
		'voucher.linked': 'The voucher is linked to an invoice. Take the link away first.',
		'voucher.matched':
			'The voucher is held against lines of a bank statement. Take that back first, or leave what it puts on the bank account as it is.',
		'bank-account.not-found': 'There is no such bank account.',
		'bank-line.not-found': 'There is no such line.',
		'bank-statement.not-found': 'There is no such statement.',
		'bank-match.not-found':
			'What was done with the line is not there any more. Read the page again.',
		'bank.account-currency': 'The account is not in the currency of the company.',
		'bank.account-in-use':
			'Statements have been read in for the bank account, so its account of the books cannot be another one and it cannot be removed. It can be hidden.',
		'bank.account-taken': 'Another bank account has that account of the books already.',
		'bank.failed': 'It could not be kept.',
		'bank.layout-invalid': 'The columns that were chosen do not go with the file.',
		'bank.layout-unknown': 'It cannot be told which column is which. Point them out.',
		'bank.name-missing': 'The bank account needs a name.',
		'bank.not-confirmed': 'There is something in the file that has to be confirmed first.',
		'bank.number-invalid': 'It is not the number of an account at a bank.',
		'bank.number-taken': 'Another bank account has that number already.',
		'bank.stopped': 'The file cannot be read in as it is.',
		'bank.amount-differs':
			'What the voucher puts on the bank account is not what is taken of the lines.',
		'bank.amount-too-large': 'It is more than is left of the line, or the other way.',
		'bank.line-done': 'The line is done already. Read the page again.',
		'bank.reason-missing': 'Say why the line is struck out.',
		'bank.several-accounts': 'A payment is of one bank account.',
		'bank.voucher-matched': 'A line of the bank account is held against the voucher already.',
		'payment.loss-of-supplier': 'Only a claim on a customer can be written off.',
		'voucher.of-supplier-invoice':
			'The voucher goes with an invoice from a supplier. Change or remove the invoice instead.',
		'voucher.of-cash-closing':
			'The voucher has the unpaid invoices of the year. Take it back under Fiscal years instead.',
		'cash-closing.not-found': 'There is no such voucher of unpaid invoices.',
		'cash-closing.nothing': 'Nothing is left to enter at the end of that year.',
		'cash-closing.posted': 'The voucher is posted and cannot be taken back.',
		'cash-closing.too-early': 'The fiscal year has not ended.',
		'cash-closing.used':
			'One of the invoices has been paid or credited since. Take that back first.',
		'cash-closing.included':
			'The invoice was entered at the end of the year. Take that back under Fiscal years first, or enter a credit note.',
		'invoice.year-not-closed':
			'The invoice was not paid at the end of the year and is not in the books. Enter the unpaid invoices of the year under Fiscal years first.',
		'payment.year-not-closed':
			'The invoice was not paid at the end of the year and is not in the books. Enter the unpaid invoices of the year under Fiscal years first.',
		'invoice-settings.method-used':
			'There are invoices from that time already, entered by the other method.',
		'invoice-settings.method-within-year':
			'The method is changed on the day that a fiscal year begins.',
		'document.of-supplier-invoice':
			'The document belongs to an invoice from a supplier. Change or remove the invoice instead.',
		'voucher.of-payment': 'The voucher goes with a payment. Take the payment back instead.',
		'invoicing.failed': 'It could not be saved. Nothing is changed.',
		'language.invalid': 'The language is Swedish or English.',
		'logo.not-an-image': 'The logotype has to be a picture in PNG or JPEG.',
		'logo.not-found': 'There is no logotype.',
		'logo.too-large': 'The picture is too large.',
		'number-format.begun': 'The numbering has begun, so the first number cannot be changed.',
		'number-format.brace': 'A brace { or } lacks its other half.',
		'number-format.character': 'The format has a character that it may not have.',
		'number-format.empty': 'Write what the number is to look like, such as {nr}.',
		'number-format.first-invalid': 'The first number has to be from 1 to 999999999.',
		'number-format.no-number': 'The format has to have the running number: {nr}.',
		'number-format.not-here': 'One of the variables is for invoice numbers only.',
		'number-format.too-long': 'The format is too long.',
		'number-format.two-numbers': 'The running number {nr} can only be there once.',
		'number-format.unknown-variable': 'The format has a variable that does not exist.',
		'payment-days.invalid': 'The number of days has to be a whole number, at most 365.',
		'payment.bankgiro-invalid': 'The bankgiro number is not right. Check its digits.',
		'payment.bic-invalid': 'The BIC is not right. It has 8 or 11 characters.',
		'payment.iban-invalid': 'The IBAN is not right. Check its digits.',
		'payment.plusgiro-invalid': 'That is not a plusgiro number.',
		'supplier-invoice.account-missing': 'Choose the account of the line.',
		'supplier-invoice.amount-missing': 'Only one line can be without an amount.',
		'supplier-invoice.credited': 'The invoice has a credit note. Remove that first.',
		'supplier-invoice.date-missing': 'Enter the date of the invoice.',
		'supplier-invoice.difference':
			'The lines and the VAT do not come to the amount of the invoice.',
		'supplier-invoice.no-lines': 'The invoice needs a line with an account.',
		'supplier-invoice.no-vat-there': 'There is no VAT to enter with the VAT that is chosen.',
		'supplier-invoice.nothing-left': 'Nothing is left of the amount for the line that has none.',
		'supplier-invoice.number-missing': 'Enter the number of the invoice.',
		'supplier-invoice.other-currency': 'The invoice that is credited is in another currency.',
		'supplier-invoice.other-supplier': 'The invoice that is credited is from another supplier.',
		'supplier-invoice.posted':
			'The invoice is posted and cannot be changed. Remove it and enter it anew.',
		'supplier-invoice.supplier-missing': 'Choose a supplier.',
		'supplier-invoice.total-missing': 'Enter the amount of the invoice.',
		'supplier-invoice.vat-missing': 'Choose the VAT of the line.',
		'supplier-invoice.voided': 'The invoice is withdrawn.',
		'supplier.in-use': 'The supplier has invoices and cannot be removed. Hide it instead.',
		'supplier.name-missing': 'The supplier needs a name.',
		'supplier.not-found': 'There is no such supplier.',
		'supplier.number-taken': 'Another supplier has that number.',
		'vat-code.unknown': 'There is no such VAT rate.',
		'vat-number.invalid': 'That is not a VAT number.',
		'currency.unknown': 'There is no such currency.'
	}
};
