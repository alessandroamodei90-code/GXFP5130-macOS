<p align="center"><img src="app/Icona/icona-1024.png" width="160" alt="Icona di Impronta"></p>

# GXFP5130-macOS – lettore d'impronte Goodix su macOS (Hackintosh)

Il MateBook D16 2024 ha un sensore d'impronte Goodix **GXFP5130** nel tasto di accensione. Questo progetto lo fa
funzionare su macOS Tahoe per **`sudo`** e per **sbloccare la schermata di blocco**, con una piccola app per gestirlo.
Facoltativi, ognuno con il suo interruttore: **richieste di amministratore**, **schermata di accesso** dopo un riavvio e
**risveglio del Mac con un tocco**.

**Non è Touch ID**: manca il Secure Enclave, quindi Apple Pay e le richieste Touch ID del portachiavi chiedono sempre la
password. La password funziona sempre.

**Provato su:** Huawei MateBook D16 2024 (MCLF-XX, i5-12450H), macOS 26 Tahoe, OpenCore – la EFI completa è in
[Hackintosh-Tahoe-Matebook-D16-2024](https://github.com/alessandroamodei90-code/Hackintosh-Tahoe-Matebook-D16-2024). Altri portatili con il GXFP5130 dietro la casella dell'EC (altri modelli
Huawei/Honor Intel) potrebbero funzionare adattando l'SSDT, ma non sono provati: segnalazioni benvenute nelle Issue.

**Download:** `GXFP5130.kext` e `SSDT-GXFP.aml` già compilati sono nelle [Releases](../../releases/latest) (controlla la
versione: per il risveglio col tocco serve il kext 0.2.0 o successivo, altrimenti va compilato); la parte
in userspace (servizio, PAM, agente, app) si compila sul Mac con gli script qui sotto.

English version: [README.md](README.md).

## Come funziona

```
tasto di accensione ── casella eSPI dell'EC ── GXFP5130.kext ── servizio gxfp_fp (root) ──┬── pam_gxfp.so  (sudo)
                       (MMIO 0xFE800000)        + SSDT-GXFP     TLS-PSK, cattura,          ├── gxfp-agent   (schermata di blocco)
                                                                                          ├── gxfp-login   (schermata di accesso)
                                                                                          ├── GXFPAuth     (richieste di amministratore)
                                                (metodi GPIO)   confronto, impronte        └── Impronta.app (stato, dita)
```

| Pezzo | Cartella | Cosa fa |
|---|---|---|
| `GXFP5130.kext` | `kext/` | Ponte solo-root verso la casella dell'EC: legge la finestra, scrive un frame, impulsi read/write-done, attesa IRQ. Scrive solo con il boot-arg `-gxfpwrite`. Nessuna logica del sensore nel kernel. Dalla 0.2.0 può anche attivare il pin di interrupt del sensore durante lo stop (`tocco.hpp`), solo se lo chiede il servizio |
| `SSDT-GXFP.aml` | `acpi/` | Aggiunge `GFIR/GFWD/GFRD/...` sotto `\_SB.SPBA`: macOS lascia a un kext solo i metodi del proprio dispositivo, quindi questi avvolgono `\_SB.GGIV/SGOV/GGOV` per i tre pin del sensore |
| gxfpmoc per macOS | `gxfpmoc/` | [Void755/gxfpmoc](https://github.com/Void755/gxfpmoc) (protocollo, TLS-PSK, decodifica immagini) con il trasporto Linux `/dev/gxfp` sostituito da `src/io/dev_iokit.c` |
| `gxfp_fp` | `match/` | Registrazione / verifica e **servizio** (`gxfp_fp daemon`, LaunchDaemon `local.gxfpd`). Confronto FAST/BRIEF/RANSAC "sigfm" di MateBookFP. Impara dalle pressioni riconosciute bene (fino a 24 viste in più per dito). Dopo 5 dita sbagliate di fila l'impronta è sospesa finché non sblocchi lo schermo con la password. Il sensore resta a riposo quando il Mac dorme o lo schermo è spento |
| `pam_gxfp.so` | `pam/` | Modulo `auth sufficient` in `/etc/pam.d/sudo_local`: 3 pressioni o 10 secondi, poi la password. Saltato via SSH |
| `gxfp-agent` | `agent/` | LaunchAgent: sulla schermata di blocco, dopo il riconoscimento, scrive la password di login salvata nel **portachiavi di Sistema** (solo root). Serve il permesso Accessibilità. Il servizio risponde solo all'agente compilato insieme a lui (hash della firma) |
| `gxfp-login` | `agent/`, `accesso/` | Lo stesso alla schermata di accesso, un tentativo per schermata. Le regole di accesso di macOS non cambiano. Solo per Mac con un unico utente |
| `GXFPAuth.bundle` | `amministratore/` | Componente di autorizzazione per 14 permessi di amministratore di macOS (Impostazioni di Sistema, installazioni...). Passa la password salvata a macOS, che la verifica; in ogni altro caso segue la normale finestra della password |
| `Impronta.app` | `app/` | Stato di lettore/servizio/sudo/sblocco, aggiornamento della password salvata, aggiunta e rimozione dita (30 pressioni guidate), opzioni per il risveglio col tocco e la schermata di accesso. Due azioni per Comandi Rapidi, di sola lettura: stato del lettore ed elenco delle dita registrate |
| `gxfpctl` | `tools/` | Diagnosi a basso livello (info del kext, lettura casella, IRQ, comando versione) |

## Installazione

```bash
./scarica-dipendenze.sh        # mbedTLS 3.6.8 (con controllo sha256) e MacKernelSDK in terzi/
./compila-tutto.sh             # tutto in build/ (per l'SSDT serve iasl di MaciASL)
```

1. **OpenCore**: aggiungi `build/GXFP5130.kext` (Kernel > Add, MinKernel 25.0.0), `build/SSDT-GXFP.aml` (ACPI > Add) e il
   boot-arg `-gxfpwrite`. `efi-interna.sh` lo fa sulla EFI interna con un backup (`--annulla` torna indietro);
   `prova-chiavetta.sh` fa lo stesso su una chiavetta per provare prima. Il sensore va attivato nel BIOS.
2. **Chiave del sensore**: quella di fabbrica è sigillata da Windows (DPAPI) e non si legge su macOS, quindi se ne
   scrive una nuova: `sudo ./nuova-chiave.sh` (salva prima i blocchi originali, non sovrascrive una chiave esistente),
   poi `sudo ./verifica-chiave.sh`.
3. **Registra** un dito: `sudo build/gxfp_fp enroll <utente>-indice 30` (le altre dita dall'app).
4. **sudo**: `sudo ./installa-sudo.sh` (servizio + PAM; `disinstalla` toglie tutto).
5. **Schermata di blocco**: `sudo ./sblocco.sh attiva`, poi consenti `/usr/local/bin/gxfp-agent` in
   Impostazioni di Sistema > Privacy e sicurezza > Accessibilità (`disattiva` lo toglie insieme alla password salvata).
6. **Richieste di amministratore** (facoltativo): `sudo bash amministratore/amministratore.sh --prova` prova tutto su regole
   finte e poi le toglie; `--attiva` ripete la prova e poi attiva. Le regole originali sono salvate in
   `/Library/Application Support/Impronta/regole-originali` e restano come seconda scelta; `--ripristina` le rimette.
7. **Schermata di accesso** (facoltativo): `sudo accesso/accesso.sh attiva`, poi consenti anche `/usr/local/bin/gxfp-login` in
   Accessibilità e riavvia (`disattiva` lo toglie).
8. **Risveglio col tocco** (facoltativo): servono il kext 0.2.0, VoodooGPIO e DeepIdleInputWake (da
   [S0ixStandby](https://github.com/labrouss/S0ixStandby)) con il risveglio dal trackpad non disattivato. Si accende dall'app o con
   `sudo /usr/local/bin/gxfp_fp tocco sempre` (`alimentatore` = solo con l'alimentatore, `mai` = mai). Il pin è quello del BIOS di
   questo portatile: se i registri non corrispondono, il kext rifiuta e non cambia nulla.
9. **App**: `app/build.sh` compila `Impronta.app` e la sposta in Applicazioni. Con Xcode completo ha anche l'icona a livelli
   di macOS 26 e le azioni per Comandi Rapidi; macOS le esegue solo se l'app è firmata con un certificato "Apple
   Development" (Apple ID gratuito, vedi il [README di SogliaBatteria](https://github.com/alessandroamodei90-code/SogliaBatteria/blob/main/README.it.md#comandi-rapidi-siri-e-spotlight)).
   Password salvata, registrazione ed eliminazione delle dita non sono disponibili da Comandi Rapidi, per scelta.

Se ricompili `gxfp-agent` o `gxfp-login` da sorgenti modificati o con un altro compilatore, il loro hash cambia: installa di nuovo
il servizio con `sblocco.sh attiva` (e `accesso.sh attiva`) e ridai il permesso Accessibilità.

**Sicurezza, in parole semplici.** Per la schermata di blocco, quella di accesso e le richieste di amministratore la password di login
viene salvata nel portachiavi di Sistema, leggibile da root: chi ottiene root sul Mac può leggerla. Un dito è meno rigoroso di una
password, e questo non è un sistema certificato. Se per te non è accettabile, lascia spente le parti facoltative.

Impronte registrate, immagini e chiave restano in `/var/db/gxfp` (root, 0700) e non entrano mai nel repo
(vedi `.gitignore`).

## Cose imparate per strada

- **Sensore bloccato in `locked`** dopo una connessione TLS fallita: risponde solo alla richiesta di stato. Si sblocca
  con lo stesso recupero che il driver Linux fa dopo ogni errore (avviso di alimentazione, sblocco TLS, riavvio del
  microcontrollore); il servizio lo fa da solo, `sblocca-sensore.sh` a mano.
- **La chiave non si perde allo spegnimento.** Il sensore tiene una sola chiave. Quando non coincideva era appena
  partito Windows: il driver Goodix non riesce ad aprire il blocco scritto da macOS, quindi genera una chiave nuova e la
  scrive nel sensore (in quel momento cambia `C:\ProgramData\Goodix\Goodix_Cache.bin`). Poi macOS rimetteva la sua, e così via.
- **Doppio avvio con Windows, chiave condivisa**: macOS usa la chiave di Windows, così nessuno dei due la riscrive.
  1. Su macOS: `sudo ./prepara-windows.sh` (sospende la riscrittura automatica), poi avvia Windows e usa Windows Hello
     una volta (registra di nuovo il dito se lo chiede).
  2. Su Windows: `windows/estrai-chiave.ps1` (PowerShell, stessa logica di `unseal_bb010002.py` di gxfpmoc) scrive
     `psk_windows.bin` e una copia di `Goodix_Cache.bin` accanto a sé, per esempio su una chiavetta letta da entrambi.
  3. Su macOS: `sudo ./importa-chiave-windows.sh <cartella>` prova la chiave senza scrivere, la installa solo se la
     connessione funziona, tiene da parte quella di macOS e cancella `psk_windows.bin` dalla chiavetta.
  Dopo un riavvio da macOS il driver di Windows una volta ha avuto bisogno di `pnputil /restart-device "ACPI\GXFP5130\1"`;
  con la chiave condivisa non serve più: verificato il 21/12/2026, il dito funziona su entrambi i sistemi. Disattivate l'Avvio rapido di Windows, così macOS vede la partizione
  NTFS aggiornata.
- Stop e riattivazione vanno bene: il kext rifiuta l'accesso durante lo stop e il servizio riapre il sensore al risveglio.

## Risultati su questo portatile

Prova della soglia del 28 dicembre 2026: 8 dita non registrate, 15 pressioni ciascuna. Punteggio massimo 6, quindi 0 accettate su 120
con la soglia a 9 (prima era 7). Senza errori in 120 prove il tasso vero potrebbe comunque arrivare a circa il 2,5% per pressione, e le
dita erano tutte della stessa persona. Le due dita registrate sono state accettate 18 volte su 30 alla singola pressione.

| Funzione | Verificata su questo portatile |
|---|---|
| `sudo`, schermata di blocco, sospensione dopo 5 dita sbagliate e ritorno con la password | Sì |
| Richieste di amministratore | Sì, in Impostazioni di Sistema (Utenti e gruppi). Non provate con un'installazione |
| Schermata di accesso dopo un riavvio | Sì, una volta |
| Risveglio col tocco e sblocco con lo stesso tocco | Sì, due volte |
| Batteria in stop con il sensore in ascolto | 0,35% all'ora in 5 h 25 min, come nelle notti precedenti senza |

Queste funzioni sono recenti (28 dicembre 2026). Gli script generici `accesso/accesso.sh` e `amministratore.sh` sono adattati da quelli
usati qui: ne è stata controllata la sintassi e la compilazione completa è stata ripetuta da una copia pulita, ma questa versione
esatta non è ancora stata usata per un'installazione da zero.

## Crediti e licenze

Vedi la tabella nel [README in inglese](README.md#credits-and-licences): gxfpmoc (Void755, MIT), MateBookFP
(OctoDevStudios, MIT, `LICENSE-MateBookFP`), RidgeKey (labrouss, MIT, `amministratore/LICENZE.txt`), SIGFM / goodix_sift (LGPL-2.1 o successiva, `match/COPYING.LGPL-2.1`),
gxfp5130-linux di Metrohan (GPL-2.0) e gxfp_linux_driver di Void755 (GPL), da cui deriva il trasporto del kext, mbedTLS (Apache-2.0, scaricato a parte),
MacKernelSDK (Acidanthera, APSL-2.0, scaricato a parte).
Kext, SSDT, trasporto IOKit, `gxfp_fp`, script e app sono stati scritti per questo portatile con l'aiuto di Claude (Anthropic).

**Licenza:** il kext (`kext/` e il `GXFP5130.kext` compilato) è **GPL-2.0-only** ([kext/LICENSE](kext/LICENSE)), perché il suo
trasporto deriva da driver Linux GPL. Il resto del codice scritto per questo progetto è MIT ([LICENSE](LICENSE)): usatelo pure
come base per altri portatili con sensori Goodix dietro la casella dell'EC. Le parti di terzi qui sopra mantengono le loro
licenze (LGPL per il matcher). Nelle release 1.0.0 e 1.1.0 il kext era indicato come MIT: era un errore.
