# Drift: GnuCash SE med flera användare och flera företag

Så körs `gcse-gateway` med sina bokvärdar på en server. Det som beskrivs här är byggt och provat i testerna
utom där det uttryckligen står annat; exempelfilerna ligger i [`se/gateway/examples/`](../se/gateway/examples/).
Hur gatewayen är uppbyggd och varför står i [design 11](design/11-gateway.md).

Lokalt läge (en ensam bokvärd som en person startar på sin egen dator, `gcse open`) berörs inte av det här.

## 1. Vad som körs

```
webbläsare / gcse ── HTTPS (Caddy eller nginx) ── gcse-gateway (127.0.0.1:8743) ── en gcse-server per företag
                                                    │
                                        kontrolldatabas (SQLite) + datakatalog
```

- **`gcse-gateway`** vet vilka användarna är och vilka företag de når. Den lyssnar bara på den egna datorn.
- **`gcse-server`** (bokvärden) startas av gatewayen, en per företag, och nås bara över en Unix-socket i
  gatewayens datakatalog. Bokvärdarna startas med gatewayen och hålls igång; en som kraschar startas om.
- **En proxy med TLS** är det nätet når. Gatewayen vägrar starta med en publik adress som inte är `https`
  (om den inte är den egna datorn), eftersom lösenord och kakor annars skulle gå i klartext.

## 2. Första uppsättningen

```sh
# En egen användare som äger allt och inget annat.
useradd --system --home-dir /var/lib/gcse --shell /usr/sbin/nologin gcse
install -d -o gcse -g gcse -m 700 /var/lib/gcse
install -d -o root -g gcse -m 750 /etc/gcse
install -o gcse -g gcse -m 600 se/gateway/examples/gateway.conf /etc/gcse/gateway.conf   # och redigera den

# Kontrolldatabasen och den första administratören.
export GCSE_GATEWAY_CONFIG=/etc/gcse/gateway.conf
sudo -u gcse --preserve-env=GCSE_GATEWAY_CONFIG gcse-gateway init --organisation "Byrån AB"
sudo -u gcse --preserve-env=GCSE_GATEWAY_CONFIG gcse-gateway user add anna --display-name "Anna Andersson" --admin
```

`user add` skriver ut en länk. Den som öppnar länken väljer lösenordet, så den lämnas över så att bara
användaren ser den. Länken gäller en gång och i 72 timmar; `gcse-gateway user link anna` ger en ny.
Allt övrigt (fler användare, företag, medlemmar) görs sedan i webbklienten av administratören.

Gatewayen vägrar köra som root, och vägrar läsa en inställningsfil som andra kan läsa.

Därefter tjänsten ([`gcse-gateway.service`](../se/gateway/examples/gcse-gateway.service)) och proxyn
([`Caddyfile`](../se/gateway/examples/Caddyfile)):

```sh
install -m 644 se/gateway/examples/gcse-gateway.service /etc/systemd/system/
systemctl daemon-reload && systemctl enable --now gcse-gateway
```

Enhetsfilen är granskad med `systemd-analyze verify`, men tjänsten är inte provkörd under systemd här, och
Caddy-exemplet är inte provkört (ingen Caddy i byggmiljön). Det som proxyn måste göra är litet: skicka allt
vidare till `127.0.0.1:8743` med `Host` oförändrad (gatewayen svarar bara på sin publika adress), och inte
buffra svaret på `/api/v1/companies/…/events` (händelseströmmen).

## 3. Var bokföringen ligger

| | SQLite (förval) | PostgreSQL |
|---|---|---|
| Väljs med | inget | avsnittet `[postgres]` i inställningsfilen |
| Ett företag är | filen `companies/<namn>/book.gnucash` i datakatalogen | en egen databas `gcse_<namn>` |
| Rollen behöver | – | `CREATEDB` |

Valet gäller de företag som skapas därefter; ett företag ligger kvar där det skapades. `<namn>` är slumpat
och står i `gcse-gateway company list` (fältet `directory`).

I datakatalogen finns dessutom `control.sqlite` (användare, roller, nycklar, företagsregistret och loggen;
inga lösenord i klartext och ingen bokföring) och `run/` (bokvärdarnas socketar).

En befintlig GnuCash SE-bok tas in med `gcse-gateway company adopt --file BOK.gnucash --administrator anna`
(boken kopieras in) eller `--database NAMN` (en databas som redan finns på servern i `[postgres]`).

## 4. Säkerhetskopiering

Det som ska sparas är **datakatalogen** och, med PostgreSQL, **företagens databaser**. Inställningsfilen
innehåller databasens lösenord och sparas för sig.

**Enklast och alltid riktigt: stoppa, kopiera, starta.**

```sh
systemctl stop gcse-gateway                   # bokvärdarna sparar och stannar
tar -C /var/lib -czf /backup/gcse-$(date +%F).tar.gz gcse
# med PostgreSQL dessutom, för varje företag:
pg_dump -Fc -f /backup/gcse_<namn>-$(date +%F).dump gcse_<namn>
systemctl start gcse-gateway
```

Stoppet tar några sekunder, och starten så lång tid som det tar att läsa in företagen (ungefär två sekunder
per 10 000 verifikationer).

**Under drift** går det att ta en riktig kopia av kontrolldatabasen med `sqlite3 control.sqlite ".backup
KOPIA"`, och av PostgreSQL-databaserna med `pg_dump`. En SQLite-bok som en bokvärd har öppen ska däremot
inte kopieras som fil under drift: kopian kan bli tagen mitt i en skrivning. Företag i SQLite
säkerhetskopieras därför med stoppet ovan (eller med en ögonblicksbild av filsystemet).

**Återställning:** stoppa tjänsten, lägg tillbaka datakatalogen (och databaserna med `pg_restore`), starta.
Kontrolldatabasen och företagen ska vara från samma tillfälle: ett företag som finns i registret men saknar
bok går inte att öppna, och en bok som saknas i registret syns inte förrän den tas in med `company adopt`.

Prova återställningen någon gång innan den behövs.

## 5. Uppgradering

Stoppa tjänsten, byt programmen (`gcse-gateway`, `gcse-server`, webbklientens filer), starta. Kontrolldatabasen
förs till den nya versionen vid start; en gateway av äldre version vägrar öppna en databas av nyare. Ta en
säkerhetskopia först.

## 6. Loggar

Gatewayen och bokvärdarna skriver en rad JSON per händelse på standard fel, alltså till journalen under
systemd (`journalctl -u gcse-gateway`). Varje begäran har ett id (`request_id`) som är detsamma i gatewayens
rad, i bokvärdens rad och i svaret till klienten (`X-Request-Id`). Lösenord, kakor, nycklar och länkar skrivs
aldrig; ett test söker igenom loggarna efter varje hemlighet som testerna använt.

Vem som gjort vad med användare, nycklar, medlemmar och företag står i gatewayens egen logg, som
administratören läser i webbklienten (Logg). Det som görs i bokföringen står i företagets behandlingshistorik.

## 7. Det som proxyn bör göra utöver TLS

- **Begränsa antalet anrop per avsändare** till `POST /api/v1/session`. Gatewayen spärrar ett användarnamn
  efter tio misslyckade försök och beräknar högst två lösenord åt gången, men den ser inte avsändarens
  adress bakom proxyn, och varje försök med ett påhittat namn kostar en beräkning och en rad i loggen.
- Ingen annan väg in: gatewayen lyssnar på `127.0.0.1`, och brandväggen behöver bara släppa in 443.

## 8. När något är fel

| Det som syns | Orsak och åtgärd |
|---|---|
| Gatewayen startar inte, `config.*` | Inställningsfilen: fel rättigheter (ska vara 600), okänd inställning, publik adress utan https |
| `listen.failed` | Porten är upptagen, eller en annan gateway kör redan på samma datakatalog |
| Ett företag står som "Går inte att öppna just nu" | Dess bokvärd har gett upp efter upprepade fel: se journalen för företagets id; starta om tjänsten när orsaken är åtgärdad |
| `storage.locked` i journalen | Något annat har boken öppen (en vanlig GnuCash som granskar den). Gatewayen bryter bara lås som dess egna bokvärdar lämnat efter sig |
| En användare kommer inte in | Avstängd, eller för många misslyckade försök (vänta, högst en kvart). Ny länk: Användare i webbklienten eller `gcse-gateway user link NAMN` |
| Ingen administratör kommer in | `gcse-gateway user link NAMN` på servern ger en ny länk; `user set NAMN --administrator yes` ger rollen |
