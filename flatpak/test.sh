#!/bin/bash
# Publishes an OSTree repo made by flatpak-builder on a local web server, signed with a throwaway key, and checks what a
# user would do: install LSearch from it, search, see changes of files, update. Needs root, a folder in /srv and /home,
# and the runtime in the Flatpak installation of the user, so only run it in a container.
#
#     flatpak/test.sh <repo>
set -euo pipefail

if [ -z "${LSEARCH_TEST_SESSION:-}" ]; then
    export LSEARCH_TEST_SESSION=1
    exec xvfb-run -a -s "-screen 0 1280x800x24" dbus-run-session -- "$0" "$@"
fi

app=io.github.sublet2000.LSearch
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
site=$work/site
url=http://127.0.0.1:8738
cp -r "$1" "$work/repo"

export FLATPAK_USER_DIR=${FLATPAK_USER_DIR:-$HOME/.local/share/flatpak}
export HOME; HOME=$(mktemp -d /home/lsearch-test.XXXXXX)
data=$(mktemp -d /srv/lsearch-test.XXXXXX)
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_STATE_HOME XDG_CACHE_HOME
export XDG_RUNTIME_DIR=$work/runtime GDK_BACKEND=x11 GNUPGHOME=$work/gpg
mkdir -m 700 "$XDG_RUNTIME_DIR" "$GNUPGHOME"

cleanup() {
    status=$?
    [ "$status" -eq 0 ] || cat "$work/log" 2>/dev/null || true
    flatpak kill "$app" 2>/dev/null || true
    flatpak uninstall --user -y --noninteractive "$app" >/dev/null 2>&1 || true
    flatpak remote-delete --user --force lsearch >/dev/null 2>&1 || true
    [ -z "${server:-}" ] || kill "$server" || true
    gpgconf --kill all || true
    rm -rf "$work" "$HOME" "$data"
}
trap cleanup EXIT

wait_for() {
    description=$1
    shift
    for _ in $(seq 60); do
        if "$@" >/dev/null 2>&1; then
            echo "ok: $description"
            return
        fi
        sleep 0.5
    done
    echo "FAILED: $description"
    exit 1
}

commit() {
    flatpak info --user --show-commit "$app"
}

gpg --batch --quiet --passphrase '' --quick-generate-key "LSearch test" rsa3072 sign never
key=$(gpg --list-secret-keys --with-colons | awk -F: '/^fpr/{print $10; exit}')
"$here/build-site.sh" "$work/repo" "$site" "$url" "$key" >/dev/null
python3 -m http.server --bind 127.0.0.1 --directory "$site" 8738 >/dev/null 2>&1 &
server=$!
wait_for "the web server runs" curl -fs "$url/version.txt"

# Install
flatpak install --user -y --noninteractive "$url/lsearch.flatpakref" >"$work/log" 2>&1
[ "$(flatpak remotes --user --columns=name,options | awk '$1=="lsearch"' | grep -c no-gpg-verify)" = 0 ]
echo "ok: installed from the signed repo"

# Search, in the home folder and elsewhere
mkdir -p "$HOME/files" "$HOME/.var/app/$app/config/lsearch"
touch "$HOME/files/needle-home.txt" "$data/needle-srv.txt"
cat >"$HOME/.var/app/$app/config/lsearch/lsearch.conf" <<EOF
[Database]
folder_1_active=true
folder_1_path=$HOME/files
folder_1_monitor=true
folder_2_active=true
folder_2_path=$data
folder_2_monitor=true
EOF
found() {
    flatpak run --command=lsearch-cli "$app" "$1" | grep -qF "$1"
}
not_found() {
    ! found "$1"
}
flatpak run "$app" --update-database >"$work/log" 2>&1
flatpak run "$app" >"$work/log" 2>&1 &
wait_for "the window appears" xdotool search --onlyvisible --class LSearch
wait_for "finds a file in the home folder" found needle-home.txt
wait_for "finds a file outside of it" found needle-srv.txt

# Live updates
touch "$HOME/files/new-home.txt" "$data/new-srv.txt"
wait_for "sees a new file in the home folder" found new-home.txt
wait_for "sees a new file outside of it" found new-srv.txt
rm "$HOME/files/new-home.txt"
wait_for "sees that a file was deleted" not_found new-home.txt

# The helpers
for program in pdftotext pdftoppm flatpak-spawn; do
    flatpak run --command=sh "$app" -c "command -v $program" >/dev/null || { echo "FAILED: $program is missing"; exit 1; }
done
echo "ok: pdftotext, pdftoppm and flatpak-spawn are there"

# Update
old=$(commit)
rm -rf "$site"
flatpak build-commit-from --src-repo="$1" --timestamp=now --force --subject=test "$work/repo" "app/$app/$(flatpak --default-arch)/stable" >/dev/null
"$here/build-site.sh" "$work/repo" "$site" "$url" "$key" >/dev/null
flatpak update --user -y --noninteractive "$app" >"$work/log" 2>&1
[ "$old" != "$(commit)" ] || { echo "FAILED: the update was not installed"; exit 1; }
echo "ok: updated"
