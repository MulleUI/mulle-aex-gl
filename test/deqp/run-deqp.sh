#!/usr/bin/env bash
#
# Run deqp-gles2 against the opt-in EGL shim (libEGL.so built by
# -DAEX_EGL=ON).
#
#   test/deqp/run-deqp.sh                      # dEQP-GLES2.info.*, a fast smoke
#   test/deqp/run-deqp.sh 'dEQP-GLES2.functional.buffer.*'
#   test/deqp/run-deqp.sh 'dEQP-GLES2.info.*,dEQP-GLES2.functional.buffer.*'
#
# Environment:
#   DEQP_SRC     VK-GL-CTS checkout (default ${TMPDIR:-/tmp}/vk-gl-cts-gles2)
#   DEQP_BUILD   build directory (default ${DEQP_SRC}/build-surfaceless)
#   DEQP_LOG     result file (default ${DEQP_SRC}/deqp-gles2.qpa)
#   AEXGL_LIBDIR directory holding libEGL.so (default
#                <repo>/test/dependency/Debug/lib)
#   CONFIG       dependency configuration name (Debug)
#
# The three constants below are what a surfaceless shim needs and are not
# negotiable by the suite:
#
#   --deqp-gl-config-name=rgba8888d32s8ms0
#        The shim has one config: RGBA8, 32-bit depth, 8-bit stencil. 8 is the
#        stencil depth every real ES 2.0 device uses and the one dEQP's own
#        reference code assumes; a wider stencil makes its visualisation, which
#        hardcodes a 0xff compare mask, disagree with the reference. dEQP
#        accepts the config through eglChooseConfig (32 >= 24, 8 >= 8) but then
#        post-filters the candidates with exact equality, so the default
#        rgba8888d24s8ms0 request would be rejected over the depth size. The
#        name parser accepts d32 and s8.
#   --deqp-surface-width/height=256
#        Without these dEQP asks for a pbuffer of size -1x-1 (its
#        DONT_CARE), which is not a legal pbuffer size.
#   --deqp-surface-type=pbuffer
#        The shim has no window or pixmap surfaces.
#
# The working directory matters: deqp-gles2 loads its shader and data files
# relative to the module directory it was built in.
#
set -eu

ROOT="$( cd "$( dirname "${BASH_SOURCE[0]}" )/../.." && pwd)"
SRC="${DEQP_SRC:-${TMPDIR:-/tmp}/vk-gl-cts-gles2}"
BUILD="${DEQP_BUILD:-${SRC}/build-surfaceless}"
MODULE="${BUILD}/modules/gles2"
BINARY="${MODULE}/deqp-gles2"
LIBDIR="${AEXGL_LIBDIR:-${ROOT}/test/dependency/${CONFIG:-Debug}/lib}"
LOG="${DEQP_LOG:-${SRC}/deqp-gles2.qpa}"

CASE="${1:-dEQP-GLES2.info.*}"

if [ ! -x "${BINARY}" ]; then
   echo "== deqp-gles2 not built yet, building it"
   "${ROOT}/test/deqp/build-deqp.sh"
fi

if [ ! -f "${LIBDIR}/libEGL.so" ]; then
   echo "error: ${LIBDIR}/libEGL.so is missing" >&2
   echo "       build the shim first:" >&2
   echo "       cd test && mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft" >&2
   exit 2
fi

cd "${MODULE}"

echo "== running ${CASE}"
echo "   libEGL from ${LIBDIR}"
echo "   results in ${LOG}"

set +e
LD_LIBRARY_PATH="${LIBDIR}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" \
   ./deqp-gles2 \
      --deqp-case="${CASE}" \
      --deqp-gl-config-name=rgba8888d32s8ms0 \
      --deqp-surface-type=pbuffer \
      --deqp-surface-width=256 \
      --deqp-surface-height=256 \
      --deqp-log-filename="${LOG}" >"${LOG}.out" 2>&1
STATUS=$?
set -e

# dEQP exits 1 when test cases failed, even though it ran to completion, so a
# plain non-zero status does not mean it crashed. A crash (segfault, SIGFPE,
# ...) kills deqp with a signal, which the shell reports as 128+signal, and
# truncates the result file so it has no trailing #endSession marker. Flag a
# run as incomplete only for those cases; otherwise the pass counts below are
# meaningful.
CRASH=0
if [ "${STATUS}" -ge 128 ]; then
   CRASH=1
fi
if ! grep -q '#endSession' "${LOG}" 2>/dev/null; then
   CRASH=1
fi

if [ "${CRASH}" -ne 0 ]; then
   echo "== deqp-gles2 did not finish (exit ${STATUS}, no #endSession): run is INCOMPLETE"
   echo "   the last case in the log is where it died"
   tail -3 "${LOG}.out"
fi

# dEQP exits 0 whether or not tests failed, so read the result file. Each
# result is a #beginTestCaseResult line followed by one <Result> element.
#
# NotSupported is a legitimate outcome for an optional feature the shim's
# fixed capability table deliberately does not advertise (dEQP still prints a
# message with it, so it must not be conflated with a real failure).
#
# CompatibilityWarning and QualityWarning are likewise not failures and are
# counted on their own line, because both are verdicts the implementation is
# entitled to and neither should make the runner exit non-zero:
#
#   CompatibilityWarning  dEQP noticed something "suspicious" about behavior
#                         the spec leaves open, e.g. a glFinish that returns
#                         immediately because there is no command queue to
#                         drain.
#   QualityWarning        the correct answer was produced, but a stricter
#                         reading of the spec exists, e.g. varyings
#                         interpolated with the projected parameter instead of
#                         the exact one.
#
# Only a status other than those four counts as a failure.
set +e
python3 - "${LOG}" <<'PYTHON'
import re
import sys

BENIGN = ("Pass", "NotSupported", "QualityWarning", "CompatibilityWarning")
WARN = ("QualityWarning", "CompatibilityWarning")

status = {}
current = None
with open(sys.argv[1], "r", errors="replace") as qpa:
    for line in qpa:
        marker = re.match(r"#beginTestCaseResult (\S+)", line)
        if marker:
            current = marker.group(1)
            continue
        result = re.search(r'<Result StatusCode="(\w+)">([^<]*)', line)
        if result and current:
            status[current] = (result.group(1), result.group(2))

passed = sorted(name for name, r in status.items() if r[0] == "Pass")
notsup = sorted(name for name, r in status.items() if r[0] == "NotSupported")
warned = sorted(name for name, r in status.items() if r[0] in WARN)
failed = sorted(name for name, r in status.items() if r[0] not in BENIGN)
print("== %d cases, %d pass, %d not-supported, %d warnings, %d failed"
      % (len(status), len(passed), len(notsup), len(warned), len(failed)))
for name in notsup:
    print("   N/A  %s: %s" % (name, status[name][1]))
for name in warned:
    print("   WARN %s: %s" % (name, status[name][1]))
for name in failed:
    print("   FAIL %s: %s" % (name, status[name][1]))
sys.exit(1 if failed else 0)
PYTHON
PARSED=$?
set -e

if [ "${CRASH}" -ne 0 ]; then
   exit 1
fi
exit ${PARSED}