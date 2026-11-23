#!/usr/bin/env bash
#
#  build.sh
#  mulle-aex-gl / experimental/fuzz
#
#  Builds the libFuzzer harnesses for the GLSL ES 1.00 compiler.
#
#  Out of tree on purpose: -fsanitize=fuzzer,address is a development-only
#  toolchain and does not belong in the library's normal mulle-sde build. The
#  only thing this script needs from mulle-sde is the crafted dependency
#  directory (for mulle-cpp-engine and friends); it finds it, or you can point
#  MULLE_AEX_GL_SDK at it yourself.
#
#     ./build.sh                 # build the harnesses
#     ./fuzz_glsl_compile        # fuzz the compiler directly (fast)
#     ./fuzz_glsl_gles2          # fuzz the compiler through the GLES2 entry
#     ./fuzz_glsl_link           # fuzz compile + program link through the GLES2 entry
#     ./fuzz_glsl_compile -runs=200000
#     ./fuzz_glsl_compile corpus  # seed corpus directory
#     ./fuzz_glsl_link -dict=glsl.dict corpus   # with the token dictionary
#
#  The library is compiled once into build/libmulle-aex-gl-fuzz.a and reused,
#  so the second harness costs one link rather than a full rebuild.
#
set -euo pipefail

S=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$S/../.." && pwd)
CC=${CC:-clang}
BUILD=${BUILD:-$S/build}

# --- the crafted dependency directory -------------------------------------

sdk=${MULLE_AEX_GL_SDK:-}
if [ -z "$sdk" ]; then
   for d in "$HOME"/.mulle/var/cache/sde/mulle-aex-gl-*/dependency/Debug; do
      if [ -f "$d/lib/libmulle-cpp-engine.a" ]; then
         sdk=$d
         break
      fi
   done
fi
if [ -z "$sdk" ]; then
   echo "no crafted dependency directory found; run 'mulle-sde craft' first," >&2
   echo "or set MULLE_AEX_GL_SDK to <...>/dependency/Debug" >&2
   exit 1
fi

# --- include shim ---------------------------------------------------------
# The library's headers are written as <mulle-aex-gl/...>. Here that should
# resolve to the working tree, not to whatever copy a consumer has installed.

if [ ! -e "$S/include/mulle-aex-gl" ]; then
   mkdir -p "$S/include"
   ln -s ../../../src "$S/include/mulle-aex-gl"
fi

# --- the library, minus the D3D11 backend ---------------------------------
# The source list comes from cmake/reflect/_Sources.cmake, so this cannot drift
# as files are added. aex_d3d11_backend.c needs the D3D11/DXGI SDKs and is not
# reachable from here; everything else is what the library is.
#
# (mulle-sde reflect regenerates that file; if it is missing, run
#  `mulle-sde reflect` in the project root.)

REFLECT=$ROOT/cmake/reflect/_Sources.cmake
test -f "$REFLECT" || { echo "missing $REFLECT; run 'mulle-sde reflect'" >&2; exit 1; }

mapfile -t SOURCES < <(sed -n '/^set( SOURCES/,/^)/p' "$REFLECT" \
   | grep -oE 'src/[a-zA-Z0-9_/]+\.c' \
   | grep -v '^src/aex_d3d11_backend\.c$' \
   | sort)
test ${#SOURCES[@]} -gt 0 || { echo "no sources parsed from $REFLECT" >&2; exit 1; }

CFLAGS=(
   -g -O1 -fno-omit-frame-pointer
   -std=gnu11 -D_GNU_SOURCE
   -Wno-unused-function -Wno-switch -Wno-unused-variable
   -fsanitize=address,fuzzer-no-link
   -I"$S/include" -I"$ROOT/src" -I"$ROOT/src/pp" -I"$sdk/include"
)
LDFLAGS=(
   -fsanitize=address,fuzzer
   -L"$sdk/lib" -lmulle-cpp-engine -lmulle-cpp-lexer -lmulle-core
   -lm -lpthread -ldl
)
# The Vulkan backend compiles for real when the headers are present.
if [ -f /usr/include/vulkan/vulkan.h ]; then
   LDFLAGS+=( -lvulkan )
fi

echo "dependency dir: $sdk"
echo "compiler:       $($CC --version | head -1)"
echo "sources:        ${#SOURCES[@]} files"

# --- compile the library once ---------------------------------------------

mkdir -p "$BUILD"
ARCHIVE=$BUILD/libmulle-aex-gl-fuzz.a
OBJECTS=()

# Only the .c mtime is checked below, but a header change can alter a struct
# layout and leave every object built from that struct ABI-incompatible with
# the rest of the archive. One such change (a field added to struct sl_expr)
# produced a fuzzer that segfaulted on inputs the tests accepted, so a changed
# header now forces a full recompile.
header_stamp=$(find "$ROOT/src" -name '*.h' -printf '%T@ %p\n' | sort -rn | head -1)
if [ -f "$BUILD/.header-stamp" ] && \
   [ "$(cat "$BUILD/.header-stamp")" != "$header_stamp" ]; then
   echo "headers changed; rebuilding all objects"
   rm -f "$BUILD"/*.o
fi
printf '%s\n' "$header_stamp" > "$BUILD/.header-stamp"

for f in "${SOURCES[@]}"; do
   o=$BUILD/$(echo "$f" | tr '/' '_' | sed 's/\.c$/.o/')
   OBJECTS+=( "$o" )
   if [ ! -e "$o" ] || [ "$ROOT/$f" -nt "$o" ]; then
      "$CC" "${CFLAGS[@]}" -c "$ROOT/$f" -o "$o"
   fi
done

rm -f "$ARCHIVE"
ar rcs "$ARCHIVE" "${OBJECTS[@]}"

# --- link the harnesses ---------------------------------------------------

for h in fuzz_glsl_compile fuzz_glsl_gles2 fuzz_glsl_link; do
   "$CC" "${CFLAGS[@]}" \
      "$S/$h.c" "$ARCHIVE" "${LDFLAGS[@]}" \
      -o "$S/$h"
   echo "built $S/$h"
done
