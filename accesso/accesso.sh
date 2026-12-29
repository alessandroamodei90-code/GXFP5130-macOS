#!/bin/zsh
# Impronta alla schermata di accesso (dopo l'avvio o "Esci"). Spenta finche' non la attivi tu.
#   sudo ./accesso.sh attiva | disattiva
# Prima: compila-tutto.sh, installa-sudo.sh e sblocco.sh attiva (la password salvata e' la stessa).
# Le regole di accesso di macOS non cambiano: gxfp-login scrive la password nel campo, una volta per schermata.
# Funziona solo se il Mac ha un unico utente e la schermata chiede solo la password.
set -e
[[ $EUID -eq 0 ]] || { echo "serve sudo"; exit 1; }
H=${0:A:h}; B=$H/../build
DM=/Library/LaunchDaemons/local.gxfpd.plist
LP=/Library/LaunchAgents/local.gxfp-login.plist
BIN=/usr/local/bin/gxfp-login

if [[ $1 == disattiva ]]; then
  rm -f $LP $BIN /var/db/gxfp/accesso
  echo "Impronta alla schermata di accesso disattivata. In Accessibilita' puoi togliere gxfp-login."; exit 0
fi
[[ $1 == attiva ]] || { echo "uso: attiva | disattiva"; exit 1; }
[[ -f $DM && -f /Library/LaunchAgents/local.gxfp-agent.plist ]] || { echo "prima esegui installa-sudo.sh e sblocco.sh attiva"; exit 1; }
[[ -x $B/gxfp-login && -x $B/gxfp_fp ]] || { echo "prima esegui compila-tutto.sh"; exit 1; }
# Il servizio accetta solo l'agente e il gxfp-login compilati insieme a lui.
cmp -s $B/gxfp-agent /usr/local/bin/gxfp-agent && cmp -s $B/gxfp_fp /usr/local/bin/gxfp_fp ||
  { echo "servizio o agente installati diversi da quelli in build/: esegui prima sblocco.sh attiva"; exit 1; }
plutil -lint -s $H/local.gxfp-login.plist

install -m 755 -o root -g wheel $B/gxfp-login $BIN
install -m 644 -o root -g wheel $H/local.gxfp-login.plist $LP
/usr/local/bin/gxfp_fp accesso si
echo "Permesso Accessibilita' (va ridato se il programma cambia):"
echo "  Impostazioni di Sistema > Privacy e sicurezza > Accessibilita' -> + -> Cmd+Shift+G -> $BIN -> attivalo"
echo "Poi riavvia. Registro: /var/log/gxfp-login.log"
