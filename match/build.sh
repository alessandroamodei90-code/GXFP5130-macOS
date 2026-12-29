#!/bin/bash
# Compila in ../build/ il servizio gxfp_fp, l'agente gxfp-agent e gxfp-login.
# Il servizio accetta solo i due programmi con la firma esatta compilata qui: per questo si compilano insieme.
# Se la firma dell'agente cambia (sorgente o compilatore nuovi), macOS richiede di nuovo il permesso Accessibilita'.
set -euo pipefail
H="$(cd "$(dirname "$0")" && pwd)"; G="$H/../gxfpmoc"; B="$H/../build"; M="$H/../terzi/mbedtls-3.6.8"
bash "$G/build-mac.sh" >/dev/null
O="$B/match-obj"; mkdir -p "$O"
SH=(-std=gnu11 -O2 -Wall -Wno-unused-function -I"$H/glibshim" -I"$H" -DGLIB_SHIM)
# __RESTRICT e la firma "hard,kill" fanno rifiutare al kernel le librerie estranee (DYLD_INSERT_LIBRARIES).
xcrun clang -O2 -Wall -o "$B/gxfp-agent" "$H/../agent/gxfp-agent.c" -framework ApplicationServices -framework CoreFoundation \
  -Wl,-sectcreate,__RESTRICT,__restrict,/dev/null
codesign -f -s - -i local.gxfp-agent -o runtime,library,hard,kill "$B/gxfp-agent"
# Senza __CGPreLoginApp, WindowServer rifiuta il programma prima del login.
xcrun clang -O2 -Wall -Wextra -o "$B/gxfp-login" "$H/../agent/gxfp-login.c" -framework ApplicationServices \
  -framework CoreFoundation -framework IOKit -Wl,-sectcreate,__RESTRICT,__restrict,/dev/null \
  -Wl,-sectcreate,__CGPreLoginApp,__cgpreloginapp,/dev/null
codesign -f -s - -i local.gxfp-login -o runtime,library,hard,kill "$B/gxfp-login"
cd_() { codesign -dvvv "$1" 2>&1 | sed -n 's/^CDHash=//p'; }
A="$(cd_ "$B/gxfp-agent")"; L="$(cd_ "$B/gxfp-login")"
[ ${#A} = 40 ] && [ ${#L} = 40 ] || { echo "firma di gxfp-agent o gxfp-login non leggibile"; exit 1; }
printf '#define AGENT_CDHASH "%s"\n#define LOGIN_CDHASH "%s"\n' "$A" "$L" > "$O/agent_cdhash.h"
xcrun clang "${SH[@]}" -c "$H/sigfm.c" -o "$O/sigfm.o"
xcrun clang "${SH[@]}" -c "$H/goodix_sift.c" -o "$O/goodix_sift.o"
xcrun clang "${SH[@]}" -Wextra -I"$O" -I"$G/include" -I"$G/mac-include" -I"$G/demos/common" -c "$H/gxfp_fp.c" -o "$O/gxfp_fp.o"
xcrun clang -std=c11 -O2 -D_DARWIN_C_SOURCE -Wall -I"$G/include" -I"$G/mac-include" -I"$G/demos/common" -I"$M/include" \
  -c "$G/demos/common/gxfp_tool.c" -o "$O/gxfp_tool.o"
xcrun clang -o "$B/gxfp_fp" "$O"/*.o "$B"/gxfpmoc-obj/*.o \
  "$M/library/libmbedtls.a" "$M/library/libmbedx509.a" "$M/library/libmbedcrypto.a" \
  -framework IOKit -framework CoreFoundation -framework Security -framework OpenDirectory -lbsm -lm
codesign -s - -f -i local.gxfpd "$B/gxfp_fp"
echo "Creati $B/gxfp_fp, gxfp-agent, gxfp-login"
xcrun clang "${SH[@]}" -c "$H/gxfp_tune.c" -o "$B/match-tune.o"
xcrun clang -o "$B/gxfp_tune" "$B/match-tune.o" "$O/sigfm.o" "$O/goodix_sift.o" -lm
echo "Creato $B/gxfp_tune"
