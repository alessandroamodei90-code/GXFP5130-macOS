#!/bin/bash
# Compila GXFPAuth.bundle e chiedi in build/. Non installa nulla.
set -euo pipefail
cd "$(dirname "$0")"; B=build/GXFPAuth.bundle/Contents; rm -rf build/GXFPAuth.bundle; mkdir -p "$B/MacOS"
F=(-framework CoreFoundation -framework IOKit -framework Security -lbsm)
xcrun clang -std=gnu11 -O2 -Wall -Wextra -Wno-deprecated-declarations -fvisibility=hidden -fstack-protector-strong \
  -mmacosx-version-min=26.0 -bundle GXFPAuth.c "${F[@]}" -o "$B/MacOS/GXFPAuth"
cat > "$B/Info.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>local.gxfp.auth</string>
<key>CFBundleName</key><string>GXFPAuth</string>
<key>CFBundleExecutable</key><string>GXFPAuth</string>
<key>CFBundlePackageType</key><string>BNDL</string>
<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
</dict></plist>
P
codesign -f -s - build/GXFPAuth.bundle 2>/dev/null
xcrun clang -O2 -Wall -Wno-deprecated-declarations chiedi.c -framework Security -o build/chiedi
echo "Creati build/GXFPAuth.bundle e build/chiedi"
