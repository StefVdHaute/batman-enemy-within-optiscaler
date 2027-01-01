#!/usr/bin/env bash
# Build the plugin and the release ZIP into build/.
# Needs x86_64-w64-mingw32-gcc, vkd3d-compiler and zip (`nix develop` supplies them).
set -euo pipefail
cd "$(dirname "$0")"
version=$(cat VERSION)
rm -rf build
mkdir -p build/hlsl build/release/plugins

# shader <array name> <source> <entry>
shader() {
  vkd3d-compiler -x hlsl -b dxbc-tpf -p ps_5_0 -e "$3" -o "build/hlsl/$1.dxbc" "$2"
  {
    echo "static const unsigned char $1[] = {"
    od -An -v -tx1 "build/hlsl/$1.dxbc" | sed 's/ \([0-9a-f][0-9a-f]\)/0x\1,/g'
    echo "};"
  } >> build/hlsl/shaders.h
}
shader prepass_opaque src/prepass.hlsl opaque
shader prepass_const_alpha src/prepass.hlsl const_alpha
shader prepass_tex_alpha src/prepass.hlsl tex_alpha
shader upscale_prepare src/upscale.hlsl prepare
shader upscale_finish src/upscale.hlsl finish

x86_64-w64-mingw32-gcc -std=gnu11 -O2 -s -Wall -Wextra -Werror=implicit-function-declaration -static -shared \
  -DVERSION="\"$version\"" -Ibuild/hlsl -o build/release/plugins/batman2.asi src/*.c ${MINGW_LDFLAGS:-} -ldxguid

cp OptiScaler.ini build/release/
cp README.md build/release/batman2-optiscaler-README.md
cp LICENSE build/release/batman2-optiscaler-LICENSE.txt
name=batman-enemy-within-optiscaler-$version
(cd build/release && zip -qr "../$name.zip" .)
echo "build/$name.zip"
