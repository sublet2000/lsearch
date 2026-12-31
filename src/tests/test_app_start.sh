#!/bin/sh
# Starts the app on a virtual display with its own home folder and checks that the window appears, that a search given
# on the command line finds a file, and that nothing is stored in the folders of FSearch.
#
#     test_app_start.sh <path of the lsearch program> [screenshot.png]
set -eu

app=$1
screenshot=${2:-}

if [ -z "${LSEARCH_TEST_SESSION:-}" ]; then
    export LSEARCH_TEST_SESSION=1
    # xvfb-run -a gives tests which start at the same time the same display, so each starts looking somewhere else
    exec xvfb-run -n $((100 + $$ % 10000)) -a -s "-screen 0 1280x800x24" dbus-run-session -- "$0" "$@"
fi

home=$(mktemp -d)
pid=
cleanup() {
    status=$?
    [ -z "$pid" ] || kill "$pid" 2>/dev/null || true
    [ "$status" -eq 0 ] || cat "$home/log" 2>/dev/null || true
    rm -rf "$home"
}
trap cleanup EXIT

export HOME="$home"
export XDG_CONFIG_HOME="$home/config" XDG_DATA_HOME="$home/data" XDG_STATE_HOME="$home/state"
export GDK_BACKEND=x11 GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 G_MESSAGES_DEBUG=all

mkdir -p "$home/files" "$XDG_CONFIG_HOME/lsearch"
touch "$home/files/needle.txt" "$home/files/other.txt"
cat >"$XDG_CONFIG_HOME/lsearch/lsearch.conf" <<EOF
[Database]
folder_1_active=true
folder_1_path=$home/files
EOF

# Builds the index without a window
"$app" --update-database >"$home/log" 2>&1
[ -s "$XDG_DATA_HOME/lsearch/lsearch.db" ] || { echo "--update-database did not save the index"; exit 1; }

"$app" --search needle >"$home/log" 2>&1 &
pid=$!

wait_for() {
    description=$1
    shift
    for _ in $(seq 100); do
        if "$@" >/dev/null 2>&1; then
            return
        fi
        kill -0 "$pid" 2>/dev/null || { echo "The app exited while waiting for: $description"; exit 1; }
        sleep 0.2
    done
    echo "Timed out while waiting for: $description"
    exit 1
}

wait_for "the window" xdotool search --onlyvisible --class LSearch
wait_for "the search result" grep -q 'search "needle": 1 of ' "$home/log"

if [ -n "$screenshot" ]; then
    sleep 1
    import -window root "$screenshot"
fi

for folder in "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME"; do
    if [ -e "$folder/fsearch" ]; then
        echo "The app used a folder of FSearch: $folder/fsearch"
        exit 1
    fi
done

if grep -E 'CRITICAL|Gtk-WARNING' "$home/log"; then
    echo "The app logged errors"
    exit 1
fi
