#!/usr/bin/env bash
#
# Build deqp-gles2 (the GLES2 module of VK-GL-CTS) so it can be pointed at the
# opt-in EGL shim instead of a real driver.
#
# The surfaceless target is what makes this independent of X11/wayland: it
# dlopens "libEGL.so", calls plain eglGetDisplay(NULL), and resolves the whole
# ES2 core entry point set through eglGetProcAddress because the shim
# advertises EGL_KHR_get_all_proc_addresses. No libGLESv2 is involved.
#
# VK-GL-CTS builds Vulkan, GLSLang, SPIR-V and the Vulkan SC pieces even when
# only an ES2 module is wanted. vk-gl-cts-gles2-only.patch removes those from
# the build; the patched surfaceless platform then has no Vulkan platform
# object at all. The patch is against
#
#    05ca62dcffe1353d8e058a6a9d759e3fa1007449
#
# of KhronosGroup/VK-GL-CTS. Set DEQP_REV to another revision and the patch may
# not apply; keep the revision pinned if you want the script to stay working.
#
set -eu

ROOT="$( cd "$( dirname "${BASH_SOURCE[0]}" )" && pwd)"
SRC="${DEQP_SRC:-${TMPDIR:-/tmp}/vk-gl-cts-gles2}"
BUILD="${DEQP_BUILD:-${SRC}/build-surfaceless}"
PATCH="${ROOT}/vk-gl-cts-gles2-only.patch"
REV="${DEQP_REV:-05ca62dcffe1353d8e058a6a9d759e3fa1007449}"
JOBS="${JOBS:-$( nproc 2>/dev/null || echo 4)}"

for tool in git cmake ninja python3; do
   if ! command -v "${tool}" > /dev/null 2>&1; then
      echo "error: ${tool} not found" >&2
      exit 2
   fi
done

if [ ! -d "${SRC}/.git" ]; then
   echo "== cloning VK-GL-CTS ${REV} into ${SRC}"
   mkdir -p "$( dirname "${SRC}")"
   git clone https://github.com/KhronosGroup/VK-GL-CTS.git "${SRC}"
fi

if ! git -C "${SRC}" rev-parse --verify --quiet "${REV}^{commit}" > /dev/null; then
   echo "== fetching ${REV}"
   git -C "${SRC}" fetch --depth 1 origin "${REV}"
else
   git -C "${SRC}" checkout --quiet "${REV}"
fi

if [ ! -f "${SRC}/external/jsoncpp/include/json/json.h" ]; then
   # The in-tree copy of jsoncpp is a stub; upstream VK-GL-CTS expects
   # external/fetch_sources.py to populate it. The GLES2 build only needs its
   # headers and sources, so take the current upstream instead of the whole
   # fetch set, and let the patch point the include path at it.
   echo "== fetching jsoncpp"
   rm -rf "${SRC}/external/jsoncpp"
   git clone --depth 1 https://github.com/open-source-parsers/jsoncpp.git \
      "${SRC}/external/jsoncpp"
fi

if git -C "${SRC}" diff --quiet -- CMakeLists.txt framework/platform; then
   echo "== applying $( basename "${PATCH}" )"
   if ! git -C "${SRC}" apply "${PATCH}"; then
      echo "error: the patch does not apply to ${REV}" >&2
      echo "       it was written against" >&2
      echo "       05ca62dcffe1353d8e058a6a9d759e3fa1007449" >&2
      exit 2
   fi
else
   echo "== patch already applied"
fi

echo "== configuring ${BUILD}"
cmake -S "${SRC}" -B "${BUILD}" -G Ninja \
   -DDEQP_TARGET=surfaceless \
   -DSELECTED_BUILD_TARGETS=deqp-gles2 \
   -DCMAKE_BUILD_TYPE=Release

echo "== building deqp-gles2"
cmake --build "${BUILD}" --target deqp-gles2 -j "${JOBS}"

echo "== deqp-gles2 at ${BUILD}/modules/gles2/deqp-gles2"