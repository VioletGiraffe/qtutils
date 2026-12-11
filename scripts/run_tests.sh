#!/bin/sh

# Builds tests/tests.pro and runs every test executable. The dependencies are checked out beside this repository
# (see tests/tests.pro), and the binaries land in ../bin. Exit code: 1 if any suite failed or was
# not built, 2 when the environment is incomplete.
# The Qt kit is resolved in order: QT_ROOT_DIR as already set (what jurplel/install-qt-action exports on CI);
# local-env.sh beside this script, git-ignored, where a developer sets it for their machine; a qmake6 or qmake
# already on PATH (a distribution's Qt).
# Arguments, all optional, in this order:
#   debug|release   the configuration to build and run; release by default
#   build           only build; nobuild only runs what is already built, for a CI job that runs the tests in a step of its own
#   <suite> [args]  run only the suite whose executable name contains <suite>; the arguments after it go to
#                   that executable, e.g. a Catch2 test spec

set -u

TESTS="qtutils_test"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

CONFIG=release
case "${1:-}" in
	debug|release)
		CONFIG="$1"
		shift
		;;
esac

BUILD=1
RUN=1
if [ "${1:-}" = build ]; then
	RUN=""
	shift
elif [ "${1:-}" = nobuild ]; then
	BUILD=""
	shift
fi

SUITE="${1:-}"
[ $# -gt 0 ] && shift

[ -z "${QT_ROOT_DIR:-}" ] && [ -f "${SCRIPT_DIR}/local-env.sh" ] && . "${SCRIPT_DIR}/local-env.sh"

if [ -n "${QT_ROOT_DIR:-}" ]; then
	QMAKE="${QT_ROOT_DIR}/bin/qmake"
	if [ ! -x "${QMAKE}" ]; then
		echo "No qmake under \"${QT_ROOT_DIR}/bin\"." >&2
		exit 2
	fi
elif command -v qmake6 >/dev/null 2>&1; then
	QMAKE=qmake6
elif command -v qmake >/dev/null 2>&1; then
	QMAKE=qmake
else
	echo "QT_ROOT_DIR is not set and no qmake is on PATH. Set QT_ROOT_DIR to the Qt kit directory, the one holding bin/qmake, or set it in a git-ignored local-env.sh beside this script." >&2
	exit 2
fi

if [ -n "${BUILD}" ]; then
	cd "${SCRIPT_DIR}/../tests" || exit 2
	# A kept .qmake.stash pins the toolchain probed when it was written, so every run probes the current one instead.
	# One is written per subproject build directory, the dependencies' included, and qmake also searches upward.
	find "${SCRIPT_DIR}/.." "${SCRIPT_DIR}/../../cpputils" "${SCRIPT_DIR}/../../cpp-template-utils" -name .qmake.stash -delete
	"${QMAKE}" -r CONFIG+="${CONFIG}" || exit 1
	make -j"$(getconf _NPROCESSORS_ONLN)" || exit 1
fi
[ -n "${RUN}" ] || exit 0

BIN="${SCRIPT_DIR}/../../bin/${CONFIG}"
# The widget tests need the offscreen platform where there is no display server
if [ "$(uname -s)" = Linux ] && [ -z "${DISPLAY:-}" ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
	QT_QPA_PLATFORM=offscreen
	export QT_QPA_PLATFORM
fi

failed=""
ran=""
for test in ${TESTS}; do
	case "${test}" in
		*"${SUITE}"*) ;;
		*) continue ;;
	esac
	ran="${ran} ${test}"

	exe="${BIN}/${test}"
	[ -x "${exe}.app/Contents/MacOS/${test}" ] && exe="${exe}.app/Contents/MacOS/${test}"
	if [ ! -x "${exe}" ]; then
		echo "${test}: not built"
		failed="${failed} ${test}"
		continue
	fi

	echo
	echo "===== ${test}"
	# --warn NoTests: a filter that matches nothing exits 0 otherwise, so a broken one would pass silently
	if [ $# -gt 0 ]; then
		"${exe}" "$@" --warn NoTests || failed="${failed} ${test}"
	else
		"${exe}" --warn NoTests || failed="${failed} ${test}"
	fi
done

if [ -z "${ran}" ]; then
	echo "No test executable matches \"${SUITE}\"." >&2
	exit 2
fi
if [ -n "${failed}" ]; then
	echo
	echo "FAILED:${failed}"
	exit 1
fi
echo
echo "All suites passed:${ran}"
