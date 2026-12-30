#!/bin/bash
# Test everything on the PC, then build the .pkg. Usage: build.sh /path/to/cecie-payload
# See README.md for what it needs.
set -e
here=$(cd "$(dirname "$0")" && pwd)
cecie=$(cd "$1" && pwd)
version=${VERSION:-1.00}
id=IV0000-FCSQ00001_00-FCSQUADUPDATER00
work=$(mktemp -d)
cd "$work"

cp -r "$cecie" cecie
(cd cecie && git init -q . && git apply "$here/../payload/changes.patch")
engine="$here/engine/main.c $here/engine/squads.c $here/engine/update.c
	cecie/source/savedata.c cecie/source/sealedkey.c cecie/source/file.c cecie/source/tiny-json.c"
includes="-I$here/engine -Icecie/include"

echo "Testing the engine and the screens"
clang-18 -Wall -g -D_GNU_SOURCE -DROOT='"ps4"' $includes "$here"/engine/{test,squads}.c cecie/source/{file,tiny-json}.c -lpthread -o test
./test > test.log || { cat test.log; exit 1; }
clang-18 -Wall -O2 -D_GNU_SOURCE "$here"/app/{ui,preview}.c -lm -o preview
mkdir screens && ./preview "$here"/app/fonts/{BarlowSemiCondensed-SemiBold,Barlow-Medium}.ttf screens

echo "Building the engine"
mkdir -p pkg/assets pkg/sce_sys/about pkg/sce_module
"$PS4_PAYLOAD_SDK/bin/orbis-clang" -Wall -Werror -O1 $includes $engine \
	-lSceFsInternalForVsh -lSceAppInstUtil -lSceSystemService -lSceUserService -o pkg/assets/engine.elf

echo "Building the app"
oo=$OO_PS4_TOOLCHAIN
for f in main ui http; do
	clang-18 --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall -D_GNU_SOURCE -DVERSION="\"$version\"" \
		-isysroot "$oo" -isystem "$oo/include" -c "$here/app/$f.c" -o $f.o
done
ld.lld-18 -m elf_x86_64 -pie --script "$oo/link.x" --eh-frame-hdr -L"$oo/lib" main.o ui.o http.o \
	-lc -lkernel -lSceNet -lSceSsl -lSceHttp -lSceSysmodule -lSceVideoOut -lScePad -lSceUserService -lSceSystemService "$oo/lib/crt1.o" -o app.elf
"$oo/bin/linux/create-fself" -in=app.elf -out=app.oelf --eboot pkg/eboot.bin --paid 0x3800000000000011

echo "Building the package"
# PkgTool wants OpenSSL 1.1: put its folder in LD_LIBRARY_PATH if the system has a newer one
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
cp "$here/app/fonts/BarlowSemiCondensed-SemiBold.ttf" pkg/assets/title.ttf
cp "$here/app/fonts/Barlow-Medium.ttf" pkg/assets/text.ttf
cp "$here/app/fonts/OFL.txt" pkg/assets/
cp "$here/icon0.png" pkg/sce_sys/
cp "$oo"/samples/hello_world/sce_sys/about/right.sprx pkg/sce_sys/about/
cp "$oo"/samples/hello_world/sce_module/* pkg/sce_module/
cd pkg
tool=$oo/bin/linux/PkgTool.Core
sfo() { "$tool" sfo_setentry sce_sys/param.sfo "$1" --type "$2" --maxsize "$3" --value "$4"; }
"$tool" sfo_new sce_sys/param.sfo
sfo APP_TYPE Integer 4 1
sfo APP_VER Utf8 8 "0$version"
sfo ATTRIBUTE Integer 4 32
# an app, not a game (gd), like Apollo
sfo CATEGORY Utf8 4 gde
sfo CONTENT_ID Utf8 48 $id
sfo DOWNLOAD_DATA_SIZE Integer 4 0
sfo SYSTEM_VER Integer 4 0
sfo TITLE Utf8 128 "FC Squad Updater"
sfo TITLE_ID Utf8 12 FCSQ00001
sfo VERSION Utf8 8 "0$version"
"$oo/bin/linux/create-gp4" -out pkg.gp4 --content-id=$id --files "$(find eboot.bin sce_sys sce_module assets -type f | tr '\n' ' ')"
"$tool" pkg_build pkg.gp4 "$work" > "$work/pkg.log" || { cat "$work/pkg.log"; exit 1; }
"$tool" pkg_validate "$work/$id.pkg" | grep -v "OK" || true
mkdir -p "$here/../dist"
cp "$work/$id.pkg" "$here/../dist/FCSquadUpdater.pkg"
ls -l "$here/../dist/FCSquadUpdater.pkg"
