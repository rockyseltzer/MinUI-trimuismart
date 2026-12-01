#!/bin/sh
# Static analysis for MinUI-trimuismart (make lint). Fails on any cppcheck
# finding, any unused function or any ShellCheck finding; with LINT_STRICT=0,
# only on cppcheck errors (for a quick look while fixing findings).
#
# cppcheck reads our C only (the cores, libretro-common and other/ are not
# tracked), for the device's 32-bit ARM, at the exhaustive check level. The
# code carries no suppression comments: the rules this program can't meet and
# each checked false positive (by file and line) are listed, with reasons, in
# workspace/misra-deviations.txt.
# ShellCheck checks every shell script we ship or run at boot, as BusyBox sh.
#
# Environment: CPPCHECK, CPPCHECK_FLAGS (for Cppcheck Premium:
# CPPCHECK=/path/to/premium/cppcheck
# CPPCHECK_FLAGS="--premium=cert-c:all --premium=misra-c-2025:all"),
# LINT_STRICT, SHELLCHECK, PLATFORM.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
CPPCHECK=${CPPCHECK:-cppcheck}
CPPCHECK_FLAGS=${CPPCHECK_FLAGS:-}
LINT_STRICT=${LINT_STRICT:-1}
SHELLCHECK=${SHELLCHECK:-shellcheck}
PLATFORM=${PLATFORM:-trimuismart}
OUT=$ROOT/build-lint

mkdir -p "$OUT/cppcheck" "$OUT/unused"
cd "$ROOT"

cppcheck_run() {
	"$CPPCHECK" -q --platform=unix32 --library=sdl --library=posix \
		-DPLATFORM="\"$PLATFORM\"" -DUSE_SDL -DBUILD_DATE='"lint"' -DBUILD_HASH='"lint"' \
		-I"$ROOT/workspace/all/common" -I"$ROOT/workspace/$PLATFORM/platform" \
		-I"$ROOT/workspace/$PLATFORM/libmsettings" -I"$ROOT/workspace/all/minarch/libretro-common/include" \
		--suppress=missingIncludeSystem --suppress="*:$ROOT/workspace/all/minarch/libretro-common/*" \
		--suppressions-list="$ROOT/workspace/misra-deviations.txt" --file-list="$OUT/c-files.txt" "$@"
}

git ls-files -co --exclude-standard '*.c' | sed "s|^|$ROOT/|" >"$OUT/c-files.txt"

# shellcheck disable=SC2086
cppcheck_run -j4 --check-level=exhaustive --cppcheck-build-dir="$OUT/cppcheck" \
	--enable=style,warning,performance,portability,information $CPPCHECK_FLAGS \
	--xml --xml-version=3 2>"$OUT/cppcheck.xml"

grep -A1 '<error ' "$OUT/cppcheck.xml" | tr '\n' ' ' | sed 's/<error /\n<error /g' |
	sed -n 's/.*id="\([^"]*\)" severity="\([^"]*\)".*<location file="\([^"]*\)" line="\([^"]*\)".*/\2 \1 \3:\4/p' |
	grep -v '^information ' >"$OUT/cppcheck.txt" || true
errors=$(grep -c '^error ' "$OUT/cppcheck.txt" || true)
total=$(wc -l <"$OUT/cppcheck.txt")
if [ "$errors" -ne 0 ] || { [ "$LINT_STRICT" = 1 ] && [ "$total" -ne 0 ]; }; then
	if [ "$LINT_STRICT" = 1 ]; then cat "$OUT/cppcheck.txt"; else grep '^error ' "$OUT/cppcheck.txt" || true; fi
	echo "lint: cppcheck: $errors errors, $total findings in all (build-lint/cppcheck.txt)" >&2
	exit 1
fi

cppcheck_run --cppcheck-build-dir="$OUT/unused" --enable=unusedFunction \
	--template='{file}:{line}:{column}: {severity}: {message} [{id}]' 2>"$OUT/unused.txt"
if grep '\[unusedFunction\]' "$OUT/unused.txt"; then
	echo "lint: unused functions" >&2
	exit 1
fi

git ls-files -co --exclude-standard skeleton workspace | while IFS= read -r f; do
	[ -f "$f" ] || continue
	case "$(head -c 20 "$f" | head -n 1)" in
	'#!/bin/sh'* | '#!/bin/bash'* | '#!/usr/bin/env sh'*) echo "$f" ;;
	*) case "$f" in *.sh) echo "$f" ;; esac ;;
	esac
done >"$OUT/scripts.txt"
tr '\n' '\0' <"$OUT/scripts.txt" | xargs -0 "$SHELLCHECK" -s busybox -f gcc

echo "lint: $(wc -l <"$OUT/c-files.txt") C files, $total cppcheck findings (build-lint/cppcheck.txt)," \
	"no unused functions; $(wc -l <"$OUT/scripts.txt") scripts, no ShellCheck findings"
