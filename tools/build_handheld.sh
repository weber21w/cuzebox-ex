#!/bin/sh
# Builds a handheld package: tools/build_handheld.sh PROFILE [VERSION]
# PROFILE is a folder in packaging/handheld, one per device and firmware.
set -eu
cd "$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
PROFILE=${1:?usage: tools/build_handheld.sh PROFILE [VERSION]}; VERSION=${2:-dev}
case "$PROFILE$VERSION" in *[!A-Za-z0-9.-]*) echo "bad profile or version" >&2; exit 2;; esac
DIR=packaging/handheld/$PROFILE
[ -f "$DIR/profile.sh" ] || { echo "no such profile: $PROFILE" >&2; exit 2; }
. "$DIR/profile.sh"
case "$(gcc -dumpmachine 2>/dev/null || true)" in
 aarch64*) : "${CROSS_COMPILE:=}" ;;
 *) : "${CROSS_COMPILE:=aarch64-linux-gnu-}"
    : "${PKG_CONFIG_LIBDIR:=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig}"; : "${PKG_CONFIG_SYSROOT_DIR:=/}"
    export PKG_CONFIG_LIBDIR PKG_CONFIG_SYSROOT_DIR ;;
esac
: "${VER_DATE:=0x$(git show -s --format=%cd --date=format:%Y%m%d HEAD)}"
# Netplay only joins players whose version names match: a release gets its name.
[ -n "${2:-}" ] && : "${VER_NAME:=$2}"
: "${VER_NAME:=}"

OBJ=_obj_/handheld-$PROFILE
build() { # name, C flags, make flags
 name=$1 cflags=$2; shift 2
 make -j "${JOBS:-4}" TARGET_RGB30=1 CROSS_COMPILE="$CROSS_COMPILE" OBD="$OBJ/$name" OUT="$OBJ/$name/cuzebox" \
  VER_DATE="$VER_DATE" VER_NAME="$VER_NAME" EXTRA_CFLAGS="$PROFILE_CFLAGS $cflags" $PROFILE_FLAGS "$@"
 "${CROSS_COMPILE}strip" "$OBJ/$name/cuzebox"
 if "${CROSS_COMPILE}readelf" --dyn-syms -W "$OBJ/$name/cuzebox" | grep -E "$PROFILE_SDL_FORBIDDEN"; then
  echo "uses SDL functions the firmware lacks" >&2; exit 1
 fi
 need=$("${CROSS_COMPILE}readelf" -V "$OBJ/$name/cuzebox" | grep -o 'GLIBC_[0-9.]*' | sed s/GLIBC_// | sort -Vu | tail -n 1)
 [ "$(printf '%s\n%s\n' "$need" "$PROFILE_GLIBC_MAX" | sort -V | tail -n 1)" = "$PROFILE_GLIBC_MAX" ] ||
  { echo "needs glibc $need, firmware has $PROFILE_GLIBC_MAX" >&2; exit 1; }
}
rm -rf "$OBJ"; mkdir -p "$OBJ/play"
# Measurements of real games, taken on the device, let the compiler arrange the
# CPU core for speed. Functions changed since then are simply built without.
cp "$DIR"/pgo/*.gcda "$OBJ/play/"
build play "-fprofile-use -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch"
build api "" FLAG_DEBUGGER=1 FLAG_API_SERVER=1 FLAG_ICAP=1 FLAG_IREP=1

STAGE=$OBJ/stage; APP=$STAGE/CUzeboxEX; mkdir -p "$APP/themes" dist
cp "$DIR/CUzeboxEX.sh" "$STAGE/"; cp "$DIR/config.default.cfg" "$DIR/README.txt" LICENSE icon.png "$APP/"
cp "$OBJ/play/cuzebox" "$APP/cuzebox"; cp "$OBJ/api/cuzebox" "$APP/cuzebox-api"
for t in themes/*.cfg; do [ "$t" = themes/custom.cfg ] || cp "$t" "$APP/themes/"; done
chmod 755 "$STAGE/CUzeboxEX.sh" "$APP/cuzebox" "$APP/cuzebox-api"; sh -n "$STAGE/CUzeboxEX.sh"
NAME=CUEX-$VERSION-$PROFILE
rm -f "dist/$NAME.zip"; (cd "$STAGE" && zip -qr - CUzeboxEX.sh CUzeboxEX) > "dist/$NAME.zip"
(cd dist && sha256sum "$NAME.zip" > "$NAME-SHA256SUMS.txt")
echo "dist/$NAME.zip (VER_NAME ${VER_NAME:-from git})"
