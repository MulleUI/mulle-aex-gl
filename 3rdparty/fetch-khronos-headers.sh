#!/usr/bin/env bash
#
# Fetch the Khronos GLES2 headers that src/GLES2/gl2.h falls back to on a
# platform without a system <GLES2/gl2.h> (mingw/Windows; Linux reaches the
# system header through #include_next and needs none of this).
#
# The headers are generated files published by Khronos, so they are *not*
# stored in this repository. This script fetches the exact revisions the fork
# was built against and verifies each one by SHA-256, which is what makes the
# build reproducible without vendoring the files.
#
# Two registries are involved:
#
#   OpenGL-Registry   api/GLES2/gl2.h, api/GLES2/gl2platform.h
#   EGL-Registry      api/KHR/khrplatform.h
#
# Run this once before a Windows/mingw build, and whenever you want to
# re-verify the fetched copy:
#
#   ../../3rdparty/fetch-khronos-headers.sh
#
set -eu

OPENGL_REGISTRY_REV="b5347190693b1aac68e2c4c55ea19ce1f5c70306"
EGL_REGISTRY_REV="57b4876de0f33677ece92dd9de0ef105ce69139d"

ROOT="$( cd "$( dirname "${BASH_SOURCE[0]}" )" && pwd)"
DEST="${ROOT}/khronos"

# dest-relative-path | registry repo | registry revision | raw path | sha256
FILES="
GLES2/gl2.h|KhronosGroup/OpenGL-Registry|${OPENGL_REGISTRY_REV}|api/GLES2/gl2.h|3a2855122942ddc6bed5195cae901a8468e7c633ac999e3f3d70b98949a28652
GLES2/gl2platform.h|KhronosGroup/OpenGL-Registry|${OPENGL_REGISTRY_REV}|api/GLES2/gl2platform.h|f5da0747540a50be5f44aad264aae45bdf157a192c40f17487dd9a2f99c71b6c
KHR/khrplatform.h|KhronosGroup/EGL-Registry|${EGL_REGISTRY_REV}|api/KHR/khrplatform.h|7b1e01aaa7ad8f6fc34b5c7bdf79ebf5189bb09e2c4d2e79fc5d350623d11e83
"

if command -v curl > /dev/null 2>&1; then
   fetch() { curl -sSfL --max-time 60 "$1" -o "$2"; }
elif command -v wget > /dev/null 2>&1; then
   fetch() { wget -q -O "$2" "$1"; }
else
   echo "error: need curl or wget" >&2
   exit 2
fi

if command -v sha256sum > /dev/null 2>&1; then
   hash() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum > /dev/null 2>&1; then
   hash() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
   echo "error: need sha256sum or shasum" >&2
   exit 2
fi

status=0
echo "${FILES}" | while IFS='|' read -r rel repo rev raw sum; do
   [ -z "${rel}" ] && continue
   out="${DEST}/${rel}"
   url="https://raw.githubusercontent.com/${repo}/${rev}/${raw}"
   mkdir -p "$( dirname "${out}")"
   echo "== ${rel}  (${repo}@${rev:0:12})"
   if ! fetch "${url}" "${out}"; then
      echo "error: could not fetch ${url}" >&2
      exit 2
   fi
   got="$( hash "${out}")"
   if [ "${got}" != "${sum}" ]; then
      echo "error: ${rel} checksum mismatch" >&2
      echo "       expected ${sum}" >&2
      echo "       got      ${got}" >&2
      rm -f "${out}"
      exit 2
   fi
done

echo "== Khronos headers in ${DEST}"
