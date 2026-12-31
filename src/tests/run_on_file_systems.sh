#!/bin/sh
# Runs the file system tests and the benchmark on ext4 and btrfs, each in a disk image that is mounted for the run.
# Needs root for mounting. The tests themselves run as the user who called sudo.
#
#     sudo src/tests/run_on_file_systems.sh <build folder> [number of files for the benchmark]
set -eu

build=$(realpath "$1")
num_files=${2:-100000}
user=${SUDO_USER:-root}
work=$(mktemp -d)
chmod 755 "$work"

cleanup() {
    umount "$work"/*.mnt 2>/dev/null || true
    rm -rf "$work"
}
trap cleanup EXIT

run() {
    runuser -u "$user" -- env TMPDIR="$mount_point" "$@"
}

for file_system in ext4 btrfs; do
    image=$work/$file_system.img
    mount_point=$work/$file_system.mnt
    truncate -s 2G "$image"
    "mkfs.$file_system" -q "$image"
    mkdir "$mount_point"
    mount -o loop "$image" "$mount_point"
    chmod 1777 "$mount_point"

    echo "== $file_system: tests"
    run "$build/src/tests/test_file_system"
    echo "== $file_system: benchmark"
    run "$build/src/tests/benchmark_database" "$num_files"
    umount "$mount_point"
    rm "$image"
done
