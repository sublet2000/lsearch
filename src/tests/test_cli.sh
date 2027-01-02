#!/bin/sh
# Builds an index of a few files with the app and searches it from the command line.
#
#     test_cli.sh <path of the lsearch-cli program> <path of the lsearch program>
set -eu

cli=$(realpath "$1")
app=$(realpath "$2")

if [ -z "${LSEARCH_TEST_SESSION:-}" ]; then
    export LSEARCH_TEST_SESSION=1
    # xvfb-run -a gives tests which start at the same time the same display, so each starts looking somewhere else
    exec xvfb-run -n $((100 + $$ % 10000)) -a dbus-run-session -- "$0" "$@"
fi

home=$(mktemp -d)
trap 'rm -rf "$home"' EXIT
export HOME="$home" XDG_CONFIG_HOME="$home/config" XDG_DATA_HOME="$home/data" XDG_STATE_HOME="$home/state"
export GDK_BACKEND=x11 GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=UTC
files=$home/files
mkdir -p "$files/sub" "$XDG_CONFIG_HOME/lsearch"
printf 12345 >"$files/b five.txt"
printf 1 >"$files/a.txt"
printf 123 >"$files/sub/c.ogg"
printf 1234567 >"$files/sub/$(printf 'line\nbreak.log')"
touch "$files/sub/quote\",comma"
touch -d '2001-02-03 04:05:06' "$files/a.txt"
cat >"$XDG_CONFIG_HOME/lsearch/lsearch.conf" <<CONFIG
[Database]
folder_1_active=true
folder_1_path=$files
CONFIG

status=0
fail() {
    printf 'FAILED: %s\n' "$1"
    status=1
}

# expect <exit status> <output, with %b escapes> <arguments>
expect() {
    expected_status=$1
    printf '%b' "$2" >"$home/expected"
    shift 2
    actual_status=0
    "$cli" "$@" >"$home/actual" 2>"$home/errors" || actual_status=$?
    [ "$actual_status" -eq "$expected_status" ] || fail "lsearch-cli $*: status $actual_status: $(cat "$home/errors")"
    [ "$(od -c "$home/expected")" = "$(od -c "$home/actual")" ] || fail "lsearch-cli $*: $(od -c "$home/actual")"
}

expect 2 '' a.txt
grep -q -- '--update-database' "$home/errors" || fail 'no hint how to create the index'

"$app" --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }

# An index which can't be saved is a failure. Without a session bus everything else works the same.
if XDG_DATA_HOME=/dev/null/data "$app" --update-database >"$home/log" 2>&1; then
    fail 'no error although the index could not be saved'
fi
DBUS_SESSION_BUS_ADDRESS=unix:path=/nowhere "$app" --update-database >"$home/log" 2>&1 || fail "without a bus: $(cat "$home/log")"
# The app was never started before
mkdir -p "$home/new/sub"
touch "$home/new/sub/first.txt"
HOME="$home/new" XDG_CONFIG_HOME="$home/new/config" XDG_DATA_HOME="$home/new/data" "$app" --update-database >"$home/log" 2>&1 \
    || fail "without a config: $(cat "$home/log")"
"$app" --version | grep -q '^LSearch [0-9]' || fail 'no version'

expect 0 "$files/a.txt\n" a.txt
expect 0 "$files/b five.txt\n" five txt
expect 1 '' nothing
expect 0 "$files/a.txt\n$files/b five.txt\n" ext:txt
expect 0 "$files/b five.txt\n$files/a.txt\n" --descending ext:txt
expect 0 "$files/a.txt\n$files/sub/c.ogg\n$files/b five.txt\n" --sort size 'file:size:<6 !size:0'
expect 0 "$files/b five.txt\n$files/sub/c.ogg\n" -s size -d -n 2 'file:size:<6 !size:0'
expect 0 "$files/sub/c.ogg\n" -s size -o 1 -n 1 'file:size:<6 !size:0'
expect 0 "$files/sub/c.ogg\n$files/a.txt\n$files/b five.txt\n" -s extension 'file: !break !quote'
expect 0 '3\n' --count -s type 'file: !break !quote'
expect 0 '' -n 0 a.txt
expect 0 '' -o 100 ext:txt
expect 0 "a.txt\t1\t2001-02-03 04:05:06\t$files\n" -c name,size,modified,path a.txt
expect 0 "$files\t\n" -c name,path "exact:$files"
expect 0 "name\textension\na.txt\ttxt\n" --header -c name,extension a.txt
expect 0 "$files/sub/line\nbreak.log\0000" -0 break
expect 0 "name,size\n\"line\nbreak.log\",7\n" --csv -c name,size break
expect 0 "name\n\"quote\"\",comma\"\n" --csv -c name quote
expect 0 '2\n' --count ext:txt
expect 1 '0\n' --count nothing
expect 0 "$files/a.txt\n" --regex '^a.*t$'
expect 0 "$files/b five.txt\n" ext:txt content:1234
expect 1 '' content:missing
expect 0 "$files/sub/c.ogg\n" --filter Audio ''
expect 2 '' --filter Nonsense a
expect 2 '' --columns name,nonsense a
expect 2 '' --sort nonsense a
expect 2 '' --sort owner a
expect 2 '' --columns created a
expect 2 '' --limit x a
expect 2 '' --csv --null a
expect 2 '' --database "$home/log" a

# Several processes have to be able to use the index at the same time
exec 9<"$XDG_DATA_HOME/lsearch/lsearch.db"
flock --shared 9
expect 0 "$files/a.txt\n" a.txt

exec 9<&-

# A separate instance with its own settings, which only has some files and saves its index somewhere else
expect 2 '' --instance second a
expect 2 '' --instance ../second a
mkdir -p "$XDG_CONFIG_HOME/lsearch-second" "$home/index"
cat >"$XDG_CONFIG_HOME/lsearch-second/lsearch.conf" <<CONFIG
[Interface]
database_folder=$home/index
[Database]
folder_1_active=true
folder_1_path=$files
include_only_files=*.TXT;*.csv
CONFIG
"$app" --instance second --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }
[ -f "$home/index/lsearch-second.db" ] || fail 'the index is not in the chosen folder'
expect 0 "$files/a.txt\n$files/b five.txt\n" --instance=second file:
expect 0 "$files/sub\n" --instance second exact:sub
expect 0 "$files/sub/c.ogg\n" c.ogg

# The running app answers, also about files it hasn't saved yet
app_name=io.github.sublet2000.LSearch.instance_running
app_path=/io/github/sublet2000/LSearch/instance_running
call() {
    method=$1
    shift
    gdbus call --session --dest "$app_name" --object-path "$app_path" --method "$method" "$@" 2>&1
}
wait_for() {
    for _ in $(seq 100); do
        if "$@" >/dev/null 2>&1; then
            return 0
        fi
        sleep 0.1
    done
    fail "timeout: $* (app: $(kill -0 "$app_pid" 2>&1 && echo running), log: $(grep -v "monitor" "$home/log" | tail -40))"
}
mkdir -p "$XDG_CONFIG_HOME/lsearch-running"
cat >"$XDG_CONFIG_HOME/lsearch-running/lsearch.conf" <<CONFIG
[Database]
folder_1_active=true
folder_1_path=$files
CONFIG
"$app" --instance running --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }
"$app" --instance running >"$home/log" 2>&1 &
app_pid=$!
wait_for call io.github.sublet2000.LSearch1.Search a "{}"
expect 0 '2\n' --instance running --count ext:txt
touch "$files/new.txt"
call io.github.sublet2000.LSearch1.UpdateIndex >/dev/null
wait_for "$cli" --instance running exact:new.txt
expect 0 "$files/new.txt\n" --instance running exact:new.txt
expect 1 '' --instance running --saved exact:new.txt
expect 0 "$files/b five.txt\n$files/a.txt\n" --instance running -s size -d -n 2 ext:txt
expect 0 "$files/sub/line\nbreak.log\0000" --instance running -0 break
expect 0 "name,size\n\"line\nbreak.log\",7\n" --instance running --csv -c name,size break
expect 0 "$files/b five.txt\n" --instance running ext:txt content:1234
expect 0 "$files/sub/c.ogg\n" --instance running --filter Audio ''
expect 1 '0\n' --instance running --count nothing
expect 2 '' --instance running --filter Nonsense a
expect 2 '' --instance running --columns created a
[ "$(call io.github.sublet2000.LSearch1.Search ext:txt "{'columns': <'name,size'>, 'limit': <1>}")" \
    = "(uint32 3, [['a.txt', '1']])" ] || fail 'wrong rows'
call io.github.sublet2000.LSearch1.Search a "{'nonsense': <true>}" | grep -q InvalidArgs || fail 'no error for a wrong option'
call org.freedesktop.DBus.Properties.Get io.github.sublet2000.LSearch1 NumFolders | grep -q 'uint32 2' \
    || fail 'wrong number of folders'
call org.gtk.Actions.Activate quit '[]' '{}' >/dev/null
wait "$app_pid" || fail "the app ended with status $?: $(cat "$home/log")"
expect 0 "$files/new.txt\n" --instance running exact:new.txt
rm "$files/new.txt"

# More changes at once than the kernel remembers for a program which is busy
max_events=$(cat /proc/sys/fs/inotify/max_queued_events 2>/dev/null || echo 1000000)
if [ "$max_events" -le 20000 ]; then
    mkdir -p "$home/busy" "$XDG_CONFIG_HOME/lsearch-busy"
    cat >"$XDG_CONFIG_HOME/lsearch-busy/lsearch.conf" <<CONFIG
[Database]
folder_1_active=true
folder_1_path=$home/busy
folder_1_monitor=true
CONFIG
    app_name=io.github.sublet2000.LSearch.instance_busy
    app_path=/io/github/sublet2000/LSearch/instance_busy
    "$app" --instance busy >"$home/log" 2>&1 &
    app_pid=$!
    touch "$home/busy/first"
    wait_for "$cli" --instance busy exact:first
    kill -STOP "$app_pid"
    i=0
    while [ $i -lt $((max_events / 2 + 1000)) ]; do
        : >"$home/busy/$i"
        i=$((i + 1))
    done
    kill -CONT "$app_pid"
    wait_for "$cli" --instance busy "exact:$((i - 1))"
    expect 0 "$((i + 1))\n" --instance busy --count file:
    call org.gtk.Actions.Activate quit '[]' '{}' >/dev/null
    wait "$app_pid" || fail "the app ended with status $?: $(cat "$home/log")"
fi

# A file list of a disk which isn't connected anymore
mkdir -p "$home/disk/photos" "$XDG_CONFIG_HOME/lsearch-disk"
printf 123 >"$home/disk/photos/a.jpg"
printf 12345 >"$home/disk/a.txt"
touch -d '2001-02-03 04:05:06' "$home/disk/photos/a.jpg"
expect 0 '' --create-file-list "$home/My Disk.efu" "$home/disk"
expect 2 '' --create-file-list "$home/disk.txt" "$home/disk"
expect 2 '' --create-file-list "$home/other.efu" "$home/missing"
rm -r "$home/disk"
cat >"$XDG_CONFIG_HOME/lsearch-disk/lsearch.conf" <<CONFIG
[Database]
folder_1_active=true
folder_1_path=$files
folder_2_active=true
folder_2_path=$home/My Disk.efu
CONFIG
"$app" --instance disk --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }
expect 0 "$home/disk/photos/a.jpg\n" --instance disk a.jpg
expect 0 "a.jpg\t3\t2001-02-03 04:05:06\t$home/disk/photos\n" --instance disk -c name,size,modified,path a.jpg
# Sorted by the path of the list
# The folder of a file list is sorted by the name of the list ("My Disk.efu")
expect 0 "$files/a.txt\n$home/disk/a.txt\n" --instance disk -s path exact:a.txt
expect 0 "$home/disk/a.txt\n" --instance disk filelist:disk exact:a.txt
expect 0 '4\n' --instance disk --count 'filelist:"my disk.efu"'
expect 0 '4\n' --instance disk --count filelist:
expect 1 '0\n' --instance disk --count filelist:other
expect 0 "$files/a.txt\n" --instance disk '!filelist:' exact:a.txt
expect 0 "$home/disk/a.txt\n" --instance disk "parent:$home/disk" file:

# A file list of search results
expect 2 '' --efu --csv a
header='Filename,Size,Date Modified,Date Created,Attributes'
expect 0 "$header\r\n\"$files/a.txt\",1,126256467060000000,,128\r\n" --efu exact:a.txt

exit $status
