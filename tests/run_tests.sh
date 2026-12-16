#!/bin/sh
# Run the FossDive test programs against a private Xephyr display.
# The developer's real desktop (DISPLAY) is only used as the host for the
# Xephyr window; every test command targets the nested display.

set -u

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

if [ -z "${FOSSDIVE_BIN:-}" ]; then
    FOSSDIVE_BIN="$ROOT_DIR/build/debug/fossdive"
fi
if [ -z "${FOSSDIVE_RECEIVER:-}" ]; then
    FOSSDIVE_RECEIVER="$ROOT_DIR/build/debug/tests/receiver"
fi
export FOSSDIVE_BIN FOSSDIVE_RECEIVER

if [ "$#" -gt 0 ]; then
    TESTS="$*"
else
    TESTS=""
    for t in "$ROOT_DIR"/build/debug/tests/test_*; do
        [ -x "$t" ] && TESTS="$TESTS $t"
    done
fi

fail() {
    printf 'test runner: %s\n' "$*" >&2
    exit 1
}

for tool in Xephyr xdpyinfo xprop metacity; do
    command -v "$tool" >/dev/null 2>&1 || fail "required test tool '$tool' is not installed"
done
[ -x "$FOSSDIVE_BIN" ] || fail "fossdive binary not found: $FOSSDIVE_BIN"
[ -x "$FOSSDIVE_RECEIVER" ] || fail "receiver binary not found: $FOSSDIVE_RECEIVER"

if [ -z "${DISPLAY:-}" ]; then
    fail "DISPLAY is not set. Xephyr needs a parent X display to host the nested test server."
fi

TEST_TMP=$(mktemp -d "${TMPDIR:-/tmp}/fossdive-tests.XXXXXX") || fail "mktemp failed"
chmod 700 "$TEST_TMP"
mkdir -p "$TEST_TMP/xdg"
export FOSSDIVE_TEST_TMP="$TEST_TMP"
export XDG_CONFIG_HOME="$TEST_TMP/xdg"

XEPHYR_PID=""
WM_PID=""
FAILED=0
FAILED_LOGS=""

cleanup() {
    trap - EXIT HUP INT TERM
    if [ -n "$WM_PID" ]; then
        kill "$WM_PID" 2>/dev/null || true
        wait "$WM_PID" 2>/dev/null || true
    fi
    if [ -n "$XEPHYR_PID" ]; then
        kill "$XEPHYR_PID" 2>/dev/null || true
        wait "$XEPHYR_PID" 2>/dev/null || true
    fi
    if [ "$FAILED" -ne 0 ]; then
        for log in $FAILED_LOGS; do
            if [ -f "$log" ]; then
                printf '\n===== tail of %s =====\n' "$log"
                tail -n 40 "$log"
            fi
        done
        for log in "$TEST_TMP/metacity.log" "$TEST_TMP/xephyr.log"; do
            if [ -f "$log" ]; then
                printf '\n===== tail of %s =====\n' "$log"
                tail -n 15 "$log"
            fi
        done
    fi
    rm -rf "$TEST_TMP"
}
trap cleanup EXIT
trap 'FAILED=1; exit 130' INT TERM

# Find a free display number and start Xephyr. Keep the parent DISPLAY for
# Xephyr itself; only test commands use the nested display.
DISPLAY_NUM=80
started=0
while [ "$DISPLAY_NUM" -lt 140 ]; do
    if [ ! -e "/tmp/.X${DISPLAY_NUM}-lock" ] && [ ! -e "/tmp/.X11-unix/X${DISPLAY_NUM}" ]; then
        NESTED=":${DISPLAY_NUM}"
        Xephyr "$NESTED" -screen 1024x768 -nolisten tcp -ac -noreset -no-host-grab \
            +extension XTEST +extension MIT-SHM +extension RANDR +extension Composite \
            >"$TEST_TMP/xephyr.log" 2>&1 &
        XEPHYR_PID=$!
        i=0
        while [ "$i" -lt 60 ]; do
            if DISPLAY="$NESTED" xdpyinfo >/dev/null 2>&1; then
                started=1
                break
            fi
            if ! kill -0 "$XEPHYR_PID" 2>/dev/null; then
                break
            fi
            sleep 0.1
            i=$((i + 1))
        done
        if [ "$started" -eq 1 ]; then
            break
        fi
        kill "$XEPHYR_PID" 2>/dev/null || true
        wait "$XEPHYR_PID" 2>/dev/null || true
        XEPHYR_PID=""
    fi
    DISPLAY_NUM=$((DISPLAY_NUM + 1))
done
[ "$started" -eq 1 ] || fail "could not start Xephyr (see $TEST_TMP/xephyr.log; DISPLAY=$DISPLAY)"

# Start a real EWMH window manager on the nested display.
DISPLAY="$NESTED" metacity --display="$NESTED" --sm-disable >"$TEST_TMP/metacity.log" 2>&1 &
WM_PID=$!
wm_ready=0
i=0
while [ "$i" -lt 60 ]; do
    if DISPLAY="$NESTED" xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q 'window id'; then
        wm_ready=1
        break
    fi
    if ! kill -0 "$WM_PID" 2>/dev/null; then
        break
    fi
    sleep 0.1
    i=$((i + 1))
done
if [ "$wm_ready" -ne 1 ]; then
    FAILED=1
    FAILED_LOGS="$TEST_TMP/metacity.log"
    fail "metacity did not become ready on $NESTED"
fi

export DISPLAY="$NESTED"
export XDG_SESSION_TYPE=x11
unset WAYLAND_DISPLAY

printf 'Test display: %s (Xephyr 1024x768, metacity)\n' "$NESTED"
status=0
for test_bin in $TESTS; do
    if [ ! -x "$test_bin" ]; then
        printf 'SKIP %s (not built)\n' "$test_bin"
        status=1
        continue
    fi
    name=$(basename "$test_bin")
    log="$TEST_TMP/$name.log"
    printf 'RUN  %s\n' "$name"
    if command -v timeout >/dev/null 2>&1; then
        timeout 120 "$test_bin" >"$log" 2>&1
        rc=$?
    else
        "$test_bin" >"$log" 2>&1
        rc=$?
    fi
    cat "$log"
    if [ "$rc" -ne 0 ]; then
        if [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ]; then
            printf 'TIMEOUT %s\n' "$name"
        fi
        FAILED=1
        FAILED_LOGS="$FAILED_LOGS $log"
        status=1
        # Make sure no test left global inputs held on the nested display.
        DISPLAY="$NESTED" "$FOSSDIVE_BIN" --keyboard-release SHIFT --log-level error >/dev/null 2>&1 || true
        DISPLAY="$NESTED" "$FOSSDIVE_BIN" --mouse-release left --log-level error >/dev/null 2>&1 || true
    fi
done

if [ "$status" -eq 0 ]; then
    printf '\nAll test suites passed.\n'
else
    printf '\nSome test suites failed.\n'
fi
exit "$status"
