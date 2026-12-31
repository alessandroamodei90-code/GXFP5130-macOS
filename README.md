<p align="center"><img src="app/Icona/icona-1024.png" width="160" alt="Impronta icon"></p>

# GXFP5130-macOS – Goodix fingerprint reader on macOS (Hackintosh)

The MateBook D16 2024 has a Goodix **GXFP5130** fingerprint sensor in the power button. This project makes it work on
macOS Tahoe for **`sudo`** and for **unlocking the lock screen**, plus a small app to manage it. Optional, each with its own
switch: **administrator dialogs**, the **login screen** after a restart, and **waking the Mac with a touch**.

It is **not Touch ID**: there is no Secure Enclave, so Apple Pay and keychain Touch ID prompts still need the password.
The password always keeps working.

**Tested on:** Huawei MateBook D16 2024 (MCLF-XX, i5-12450H), macOS 26 Tahoe, OpenCore – the full EFI is in
[Hackintosh-Tahoe-Matebook-D16-2024](https://github.com/alessandroamodei90-code/Hackintosh-Tahoe-Matebook-D16-2024). Other laptops with the GXFP5130 behind the EC mailbox (other Huawei/Honor
Intel models) may work with an adapted SSDT, but they are untested: reports are welcome in the Issues.

**Download:** the compiled `GXFP5130.kext` and `SSDT-GXFP.aml` are in [Releases](../../releases/latest) (check the version:
waking by touch needs kext 0.2.0 or later, otherwise build it); the
userspace part (daemon, PAM, agent, app) is built on your Mac with the scripts below.

Italian version: [README.it.md](README.it.md). Script and folder names are in Italian.

## How it works

```
power button ── EC eSPI mailbox ── GXFP5130.kext ── gxfp_fp daemon (root) ──┬── pam_gxfp.so   (sudo)
                (MMIO 0xFE800000)   + SSDT-GXFP     TLS-PSK, capture,       ├── gxfp-agent    (lock screen)
                                                                            ├── gxfp-login    (login screen)
                                                                            ├── GXFPAuth      (administrator dialogs)
                                    (GPIO methods)  matching, templates     └── Impronta.app  (status, fingers)
```

| Piece | Folder | What it does |
|---|---|---|
| `GXFP5130.kext` | `kext/` | Root-only bridge to the sensor's EC mailbox: read window, write frame, read/write-done pulses, wait for IRQ. Writes only with boot-arg `-gxfpwrite`. No sensor logic in the kernel. Since 0.2.0 it can also arm the sensor's interrupt pin during sleep (`tocco.hpp`), only when the daemon asks |
| `SSDT-GXFP.aml` | `acpi/` | Adds `GFIR/GFWD/GFRD/...` under `\_SB.SPBA`: macOS only lets a kext evaluate methods under its own device, so they wrap `\_SB.GGIV/SGOV/GGOV` for the three sensor pads |
| gxfpmoc for macOS | `gxfpmoc/` | [Void755/gxfpmoc](https://github.com/Void755/gxfpmoc) (protocol, TLS-PSK, image decoding) with the Linux `/dev/gxfp` transport replaced by `src/io/dev_iokit.c` |
| `gxfp_fp` | `match/` | Enroll / verify tool and the **daemon** (`gxfp_fp daemon`, LaunchDaemon `local.gxfpd`). Matching: FAST/BRIEF/RANSAC "sigfm" from MateBookFP. Learns clear matches (up to 24 extra views per finger). After 5 wrong fingers in a row the fingerprint is suspended until you unlock the screen with the password. The sensor rests while the Mac sleeps or the display is off |
| `pam_gxfp.so` | `pam/` | `auth sufficient` module in `/etc/pam.d/sudo_local`: 3 presses or 10 s, then the password. Skipped over SSH |
| `gxfp-agent` | `agent/` | LaunchAgent: on the lock screen, after a match, types the login password stored in the **System keychain** (root only). Needs Accessibility permission. The daemon answers only to the exact agent built with it (code hash) |
| `gxfp-login` | `agent/`, `accesso/` | The same at the login screen, one attempt per screen. macOS's login rules are not changed. Only for Macs with a single user |
| `GXFPAuth.bundle` | `amministratore/` | Authorization plugin for 14 macOS administrator rights (System Settings, installers...). It hands the stored password to macOS, which checks it; in every other case the original password dialog follows |
| `Impronta.app` | `app/` | Status of reader/daemon/sudo/unlock, update the stored password, add or remove fingers (30 guided presses), options for waking by touch and for the login screen. Two read-only Shortcuts actions: reader status and list of enrolled fingers |
| `gxfpctl` | `tools/` | Low-level diagnostics (kext info, mailbox peek, IRQ, version command) |

## Install

```bash
./scarica-dipendenze.sh        # mbedTLS 3.6.8 (sha256 checked) and MacKernelSDK into terzi/
./compila-tutto.sh             # everything into build/ (needs MaciASL's iasl for the SSDT)
```

1. **OpenCore**: add `build/GXFP5130.kext` (Kernel > Add, MinKernel 25.0.0), `build/SSDT-GXFP.aml` (ACPI > Add) and
   boot-arg `-gxfpwrite`. `efi-interna.sh` does it on the internal EFI with a backup (`--annulla` undoes it);
   `prova-chiavetta.sh` does the same on a USB stick for testing first. The sensor must be enabled in the BIOS.
2. **Sensor key**: the factory TLS key is sealed by Windows (DPAPI) and cannot be read on macOS, so a new one is written
   to the sensor: `sudo ./nuova-chiave.sh` (backs up the original blobs first, refuses to overwrite an existing key),
   then `sudo ./verifica-chiave.sh`.
3. **Enroll** a finger: `sudo build/gxfp_fp enroll <user>-indice 30` (later fingers from the app).
4. **sudo**: `sudo ./installa-sudo.sh` (daemon + PAM; `disinstalla` removes everything).
5. **Lock screen**: `sudo ./sblocco.sh attiva`, then allow `/usr/local/bin/gxfp-agent` in
   System Settings > Privacy & Security > Accessibility (`disattiva` removes it and the stored password).
6. **Administrator dialogs** (optional): `sudo bash amministratore/amministratore.sh --prova` tests everything on dummy
   rules and removes them; `--attiva` tests again and then turns it on. The original rules are saved in
   `/Library/Application Support/Impronta/regole-originali` and stay as the second choice; `--ripristina` puts them back.
7. **Login screen** (optional): `sudo accesso/accesso.sh attiva`, then allow `/usr/local/bin/gxfp-login` in Accessibility too
   and restart (`disattiva` removes it).
8. **Wake with a touch** (optional): needs kext 0.2.0, VoodooGPIO and DeepIdleInputWake (from
   [S0ixStandby](https://github.com/labrouss/S0ixStandby)) with trackpad wake not disabled. Turn it on in the app or with
   `sudo /usr/local/bin/gxfp_fp tocco sempre` (`alimentatore` = only on the charger, `mai` = never). The pin is the one of this
   laptop's BIOS: if the registers do not match, the kext refuses and nothing changes.
9. **App**: `app/build.sh` builds `Impronta.app` and moves it to /Applications. With the full Xcode it also gets the
   layered macOS 26 icon and the Shortcuts actions; macOS runs those only if the app is signed with an "Apple Development"
   certificate (free Apple ID, see the [SogliaBatteria README](https://github.com/alessandroamodei90-code/SogliaBatteria#shortcuts-siri-and-spotlight)). The stored password,
   enrolling and deleting are deliberately not available from Shortcuts.

Rebuilding `gxfp-agent` or `gxfp-login` from changed sources, or with another compiler, changes their hash: install the daemon
again with `sblocco.sh attiva` (and `accesso.sh attiva`) and give the Accessibility permission again.

**Security, in plain words.** For the lock screen, the login screen and administrator dialogs your login password is stored in
the System keychain, readable by root: anyone who gets root on the Mac can read it. A finger is less strict than a password,
and this is not a certified sensor stack. Leave the optional parts off if that is not acceptable for you.

Fingerprint templates, raw images and the key stay in `/var/db/gxfp` (root, 0700) and are never part of the repo
(see `.gitignore`).

## Things learned the hard way

- **Sensor stuck in `locked`** after a failed TLS handshake: only the MCU-state query answers. The fix is the same
  recovery the Linux driver runs after every error (power notify, TLS unlock, MCU reset); the daemon does it
  automatically, `sblocca-sensore.sh` does it by hand.
- **The key is not lost at power-off.** The sensor keeps one key. When it did not match, Windows had just started:
  the Goodix driver cannot open a block written by macOS, so it generates a new key and writes it to the sensor
  (`C:\ProgramData\Goodix\Goodix_Cache.bin` changes at that moment). macOS then re-uploaded its own, and so on.
- **Windows dual boot, shared key**: macOS uses the Windows key, so neither system rewrites it.
  1. On macOS: `sudo ./prepara-windows.sh` (pauses the automatic re-upload), then boot Windows and use Windows Hello
     once (re-enroll if asked).
  2. On Windows: `windows/estrai-chiave.ps1` (PowerShell, same logic as gxfpmoc `unseal_bb010002.py`) writes
     `psk_windows.bin` and a copy of `Goodix_Cache.bin` next to itself, e.g. on a USB stick both systems read.
  3. On macOS: `sudo ./importa-chiave-windows.sh <folder>` tests the key read-only, installs it only if TLS works,
     keeps the macOS key aside and deletes `psk_windows.bin` from the stick.
  After a warm reboot from macOS the Windows driver once needed `pnputil /restart-device "ACPI\GXFP5130\1"`; with the
  shared key it is no longer needed: checked on 21 Dec 2026, the finger works on both systems. Turn off Windows Fast Startup so macOS sees the NTFS partition up to date.
- Sleep/wake is fine: the kext refuses access while asleep and the daemon reopens the sensor on wake.

## Results on this laptop

Threshold test of 28 December 2026: 8 fingers that were not enrolled, 15 presses each. Best score 6, so 0 of 120 accepted at the
threshold of 9 (it was 7 before). With no failures in 120 tries the real rate could still be as high as about 2.5% per press,
and all the fingers belonged to one person. The two enrolled fingers were accepted 18 times out of 30 at a single press.

| Function | Checked on this laptop |
|---|---|
| `sudo`, lock screen, suspension after 5 wrong fingers and return with the password | Yes |
| Administrator dialogs | Yes, in System Settings (Users & Groups). Not tried with an installer |
| Login screen after a restart | Yes, once |
| Wake with a touch and unlock with the same touch | Yes, twice |
| Battery in sleep with the sensor listening | 0.35% per hour over 5 h 25 min, the same as earlier nights without it |

These functions are recent (28 December 2026). The generic scripts `accesso/accesso.sh` and `amministratore.sh` were adapted from
the ones used here: they were syntax-checked and the full build was repeated from a clean copy, but this exact version has not been
used for an installation from scratch.

## Credits and licences

| Project | Author | Licence | Used for |
|---|---|---|---|
| [gxfpmoc](https://github.com/Void755/gxfpmoc) | Void755 | MIT (`gxfpmoc/LICENSE`) | Whole userspace protocol stack, PSK provisioning, recovery |
| [MateBookFP](https://github.com/OctoDevStudios/MateBookFP) | OctoDevStudios | MIT (`LICENSE-MateBookFP`) | Architecture (daemon + PAM + agent), `pam_gxfp.c`, `gxfp-agent.c` and `unlock_d.c` are based on theirs |
| [RidgeKey](https://github.com/labrouss/RidgeKey) | Konstantinos (labrouss) | MIT (`amministratore/LICENZE.txt`) | Structure of the authorization plugin and of the script that installs it |
| SIGFM / goodix_sift (via MateBookFP, from libfprint) | M. Charette, N. England-Elbro, T. Mangliev, libfprint contributors | LGPL-2.1-or-later (`match/COPYING.LGPL-2.1`) | Matcher (`match/sigfm.c`, `goodix_sift.c`; `sigfm.orig.c` is the unmodified original) |
| [gxfp5130-linux](https://github.com/Metrohan/gxfp5130-linux) | Metrohan | GPL-2.0 | The kext's transport (mailbox access, handshake pulses and their timings) is derived from it and rewritten for IOKit; also a reference for enroll settings and recovery after errors |
| [gxfp_linux_driver](https://github.com/Void755/gxfp_linux_driver), now in gxfpmoc | Void755 | GPL (`MODULE_LICENSE("GPL")`) | Same as above: origin of the kext's transport |
| [mbedTLS](https://github.com/Mbed-TLS/mbedtls) | Arm / Trusted Firmware | Apache-2.0 | TLS-PSK, downloaded by `scarica-dipendenze.sh` |
| [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) | Acidanthera | APSL-2.0 | Building the kext (downloaded, not included) |

The kext, the SSDT, the IOKit transport, `gxfp_fp`, the scripts and the app were written for this laptop with the help
of Claude (Anthropic).

**Licence:** the kext (`kext/` and the compiled `GXFP5130.kext`) is **GPL-2.0-only** ([kext/LICENSE](kext/LICENSE)), because its
transport comes from GPL Linux drivers. The rest of the code written for this project is MIT ([LICENSE](LICENSE)): use it as
a base for other laptops with Goodix sensors behind an EC mailbox. The third-party parts above keep their own licences (LGPL
for the matcher). Releases 1.0.0 and 1.1.0 were first published with the kext marked as MIT: that was a mistake.
