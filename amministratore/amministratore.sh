#!/bin/bash
# Impronta per le richieste di amministratore di macOS. La password resta sempre disponibile.
#   sudo bash amministratore.sh --prova       prova il componente su regole finte, poi toglie tutto
#   sudo bash amministratore.sh --attiva      ripete la prova e, solo se va bene, attiva
#   sudo bash amministratore.sh --ripristina  rimette le regole originali di macOS e toglie il componente
#        bash amministratore.sh --stato
# Ogni regola originale viene copiata prima in COPIE e resta come seconda scelta (la password).
# Non tocca sudo, EFI, impronte, password salvata, servizio gxfpd o agente.
# Prima: bash build.sh. Provato solo su macOS 26.
set -uo pipefail
H="$(cd "$(dirname "$0")" && pwd)"
DST=/Library/Security/SecurityAgentPlugins/GXFPAuth.bundle
COPIE="/Library/Application Support/Impronta/regole-originali"
REGOLE="system.privilege.admin system.preferences system.preferences.accounts system.preferences.datetime
system.preferences.energysaver system.preferences.network system.preferences.printing system.preferences.security
system.preferences.sharing system.preferences.softwareupdate system.preferences.startupdisk
system.preferences.timemachine system.install.software com.apple.system-extensions.admin"
FP=local.gxfp.impronta; ORIG=local.gxfp.orig.
PROVE="local.gxfp.prova-carica local.gxfp.prova-manca local.gxfp.manca local.gxfp.prova-dito local.gxfp.nega local.gxfp.prova-nega local.gxfp.si"

leggi()  { security authorizationdb read "$1" 2>/dev/null > "$2" && plutil -lint "$2" >/dev/null 2>&1; }
togli()  { security authorizationdb remove "$1" >/dev/null 2>&1; }
val()    { plutil -extract "$2" raw -o - "$1" 2>/dev/null || true; }
elenco() { plutil -extract rule json -o - "$1" 2>/dev/null | tr -d '[]" \n' | tr ',' '\n'; }
nostra() { elenco "$1" | grep -qx "$FP"; }
# scrivi NOME FILE: scrive e rilegge
scrivi() { security authorizationdb write "$1" < "$2" >/dev/null 2>&1 && leggi "$1" "$TMP/riletta"; }
# crea NOME <<< contenuto del dict
crea() {
  { echo '<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict>'
    cat; echo '</dict></plist>'; } > "$TMP/crea"
  plutil -lint "$TMP/crea" >/dev/null && scrivi "$1" "$TMP/crea"
}
meccanismi() { printf '<key>class</key><string>evaluate-mechanisms</string><key>shared</key><false/><key>tries</key><integer>1</integer><key>mechanisms</key><array>'; printf '<string>%s</string>' "$@"; printf '</array>'; }
una_di()     { printf '<key>class</key><string>rule</string><key>k-of-n</key><integer>1</integer><key>rule</key><array>'; printf '<string>%s</string>' "$@"; printf '</array>'; }
stessa() {   # stesso contenuto, a parte le date
  local k; for k in class group rule k-of-n shared timeout allow-root authenticate-user session-owner tries; do
    [ "$(plutil -extract "$k" json -o - "$1" 2>/dev/null || val "$1" "$k")" = "$(plutil -extract "$k" json -o - "$2" 2>/dev/null || val "$2" "$k")" ] || return 1
  done; }

stato() {
  local r n=0 t=0
  [ -d "$DST" ] && echo "Componente: installato" || echo "Componente: non installato"
  for r in $REGOLE; do leggi "$r" "$TMP/s" || continue; t=$((t+1)); nostra "$TMP/s" && { n=$((n+1)); echo "  impronta  $r"; } || echo "  password  $r"; done
  echo "Regole con l'impronta: $n su $t"
}

ripristina() {
  local f r male=0
  for f in "$COPIE"/*.plist; do
    [ -f "$f" ] || continue
    r="$(basename "$f" .plist)"
    if ! leggi "$r" "$TMP/viva" || nostra "$TMP/viva"; then
      if scrivi "$r" "$f" && ! nostra "$TMP/riletta" && stessa "$f" "$TMP/riletta"; then echo "  ripristinata $r"
      else echo "  !! $r NON ripristinata (copia in $f)"; male=1; continue; fi
    else echo "  $r gia' cambiata da macOS: lasciata com'e'"; fi
    togli "$ORIG$r"; rm -f "${COPIE:?}/${r:?}.plist"
  done
  for r in $PROVE; do togli "$r"; done
  if [ $male = 0 ]; then
    togli "$FP"; rm -rf /Library/Security/SecurityAgentPlugins/GXFPAuth.bundle; rmdir "$COPIE" 2>/dev/null
  fi
  return $male
}

chiedi() { perl -e 'alarm 60; exec @ARGV' sudo -u "$U" "$TMP/chiedi" "$1"; }

prove() {
  echo "1. macOS carica il componente?"
  crea local.gxfp.prova-carica <<< "$(meccanismi GXFPAuth:prova,privileged)" && chiedi local.gxfp.prova-carica || { echo "   NO: mi fermo"; return 1; }
  echo "   si'"
  echo "2. Se il componente mancasse, macOS passerebbe alla regola successiva (la password)?"
  crea local.gxfp.si <<< '<key>class</key><string>allow</string>' &&
  crea local.gxfp.manca <<< "$(meccanismi GXFPAuthManca:prova,privileged)" &&
  crea local.gxfp.prova-manca <<< "$(una_di local.gxfp.manca local.gxfp.si)" && chiedi local.gxfp.prova-manca || { echo "   NO: mi fermo"; return 1; }
  echo "   si'"
  crea "$FP" <<< "$(meccanismi GXFPAuth:impronta,privileged builtin:authenticate,privileged)" || { echo "regola non scritta: mi fermo"; return 1; }
  echo "3. Compare un avviso: appoggia un dito REGISTRATO."
  crea local.gxfp.prova-dito <<< "$(una_di "$FP")" && chiedi local.gxfp.prova-dito
  case $? in 0) echo "   riconosciuto: macOS ha accettato la password e non l'ha mostrata al programma";; 3) echo "   mi fermo"; return 1;; *) echo "   NON riuscito: mi fermo"; return 1;; esac
  echo "4. Se il componente dice di no, macOS passa alla regola successiva (la password)?"
  crea local.gxfp.nega <<< "$(meccanismi GXFPAuth:nega,privileged)" || return 1
  crea local.gxfp.prova-nega <<< "$(una_di local.gxfp.nega)" && chiedi local.gxfp.prova-nega
  [ $? = 1 ] || { echo "   il rifiuto non viene rispettato: mi fermo"; return 1; }
  crea local.gxfp.prova-nega <<< "$(una_di local.gxfp.nega local.gxfp.si)" && chiedi local.gxfp.prova-nega || { echo "   NO: mi fermo"; return 1; }
  echo "   si'"
  local giro
  for giro in 1 2 3; do
    echo "5. Compare di nuovo l'avviso: TIENI LE DITA LONTANE dal tasto di accensione e clicca \"Usa la password\"."
    chiedi local.gxfp.prova-dito
    case $? in
      1) echo "   il pulsante funziona: richiesta passata alla password"; return 0 ;;
      0) echo "   e' stato riconosciuto un dito, quindi il pulsante non e' provato. Ripeto." ;;
      *) echo "   errore: mi fermo"; return 1 ;;
    esac
  done
  echo "   pulsante non provato: mi fermo"; return 1
}

attiva_una() {
  local r=$1 q x righe=()
  leggi "$r" "$TMP/o" || { echo "  assente      $r"; return 0; }
  nostra "$TMP/o" && { echo "  gia' attiva  $r"; return 0; }
  case "$(val "$TMP/o" class)" in
    user) [ "$(val "$TMP/o" group)" = admin ] && [ "$(val "$TMP/o" session-owner)" != true ] && [ "$(val "$TMP/o" authenticate-user)" != false ] ||
            { echo "  saltata      $r (non e' una richiesta di amministratore)"; return 0; }
          [ "$(val "$TMP/o" allow-root)" = true ] && righe+=(is-root) ;;
    rule) q=0; for x in $(elenco "$TMP/o"); do case "$x" in authenticate-admin|authenticate-admin-30|authenticate-admin-nonshared) q=1;; is-root|entitled) righe+=("$x");; *) q=0; break;; esac; done
          [ $q = 1 ] || { echo "  saltata      $r (regola non prevista)"; return 0; } ;;
    *) echo "  saltata      $r (tipo non previsto)"; return 0 ;;
  esac
  cp "$TMP/o" "$COPIE/$r.plist" && cmp -s "$TMP/o" "$COPIE/$r.plist" || { echo "  !! copia non riuscita: $r"; return 1; }
  scrivi "$ORIG$r" "$TMP/o" && stessa "$TMP/o" "$TMP/riletta" || { echo "  !! seconda copia non riuscita: $r"; return 1; }
  crea "$r" <<< "$(una_di ${righe[@]+"${righe[@]}"} "$FP" "$ORIG$r")<key>version</key><integer>$(val "$TMP/o" version | grep -E '^[0-9]+$' || echo 0)</integer>" && nostra "$TMP/riletta" || { echo "  !! non scritta: $r"; return 1; }
  echo "  attivata     $r"
}

case "${1:-}" in --stato|--prova|--attiva|--ripristina) ;; *) echo "uso: amministratore.sh --prova | --attiva | --ripristina | --stato"; exit 1;; esac
TMP="$(mktemp -d /private/tmp/gxfp-adm.XXXXXX)" || exit 1
trap 'rm -rf "${TMP:?}"' EXIT
[ "$1" = --stato ] && { stato; exit; }
[ "$(id -u)" = 0 ] || { echo "serve sudo"; exit 1; }
chmod 755 "$TMP"
if [ "$1" = --ripristina ]; then
  ripristina && echo "Fatto: regole originali di macOS, componente tolto." || { echo "Ripristino incompleto: non cancellare le copie in $COPIE e riprova."; exit 1; }
  exit
fi
U="${SUDO_USER:-}"; [ -n "$U" ] && [ "$U" != root ] || { echo "lancialo con sudo dal tuo utente"; exit 1; }
[ -S /var/run/gxfpd.sock ] || { echo "servizio gxfpd non in funzione: mi fermo"; exit 1; }
[ -d "$H/build/GXFPAuth.bundle" ] && [ -x "$H/build/chiedi" ] || { echo "prima compila: bash $H/build.sh"; exit 1; }
cp -R "$H/build/GXFPAuth.bundle" "$H/build/chiedi" "$TMP/"
codesign --verify --strict "$TMP/GXFPAuth.bundle" || { echo "firma del componente non valida: mi fermo"; exit 1; }
if ls "$COPIE"/*.plist >/dev/null 2>&1; then echo "E' gia' attiva: per riprovare usa prima --ripristina."; exit 1; fi

FATTO=0
fine() {
  trap - EXIT INT TERM HUP
  [ $FATTO = 1 ] || { echo "Tolgo tutto e rimetto le regole originali:"; ripristina && echo "Fatto: il Mac e' come prima." || echo "Ripristino incompleto: riprova con --ripristina."; }
  rm -rf "${TMP:?}"
}
trap fine EXIT; trap 'exit 130' INT TERM HUP
mkdir -p /Library/Security/SecurityAgentPlugins "$COPIE"; chown root:wheel "$COPIE"; chmod 755 "$COPIE"
[ -e "$DST" ] && { echo "$DST esiste gia': usa prima --ripristina"; exit 1; }
cp -R "$TMP/GXFPAuth.bundle" "$DST"; chown -R root:wheel "$DST"; chmod -R go-w,a+rX "$DST"
prove || exit 1
echo "PROVA OK"
[ "$1" = --prova ] && exit 0
echo "Attivo l'impronta:"
for r in $REGOLE; do attiva_una "$r" || exit 1; done
for r in $PROVE; do togli "$r"; done
FATTO=1
echo "Attiva. La password resta disponibile con \"Usa la password\"."
echo "Per tornare indietro: sudo bash $H/amministratore.sh --ripristina"
