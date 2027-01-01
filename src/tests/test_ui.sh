#!/bin/sh
# Runs the tests of the user interface on a virtual display, with a window manager if there's one.
#
# Every test gets its own process, so that it doesn't depend on what the ones before it left behind.
#
#     test_ui.sh <path of the lsearch program> <path of test_ui> [<first part of the names of the tests>]
set -eu

if [ -z "${LSEARCH_TEST_SESSION:-}" ]; then
    export LSEARCH_TEST_SESSION=1
    # xvfb-run -a gives tests which start at the same time the same display, so each starts looking somewhere else
    exec xvfb-run -n $((100 + $$ % 10000)) -a -s "-screen 0 1280x800x24" dbus-run-session -- "$0" "$@"
fi

export LSEARCH_TEST_APP="$1"
test_ui=$2
prefix=${3:-/}

if command -v openbox >/dev/null; then
    export LSEARCH_TEST_WINDOW_MANAGER=1
    config=$(mktemp -d)
    HOME=$config XDG_CONFIG_HOME=$config XDG_CACHE_HOME=$config openbox >/dev/null 2>&1 &
    window_manager=$!
    trap 'kill $window_manager 2>/dev/null || true; rm -rf "$config"' EXIT
fi

log=$(mktemp)
failed=
num_tests=0
for name in $("$test_ui" -l 2>/dev/null | sed -n "s|^# \\($prefix[^ ]*\\)\$|\\1|p"); do
    num_tests=$((num_tests + 1))
    if "$test_ui" -p "$name" >"$log" 2>&1; then
        echo "ok $name"
    else
        failed="$failed $name"
        echo "not ok $name"
        grep -v -e "-DEBUG: " "$log" || true
    fi
done
rm -f "$log"
if [ $num_tests = 0 ]; then
    echo "There's no test $prefix"
    exit 1
fi
if [ -n "$failed" ]; then
    echo "Failed:$failed"
    exit 1
fi
