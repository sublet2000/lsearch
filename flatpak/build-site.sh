#!/bin/bash
# Turns an OSTree repo made by flatpak-builder into the website which serves it: signs the repo and adds the files to
# install LSearch from it, the help pages and a start page.
#
#     flatpak/build-site.sh <repo> <output folder> <address of the site> <GPG key id>
set -euo pipefail

repo=$1 out=$2 url=${3%/} key=$4
src=$(cd "$(dirname "$0")/.." && pwd)
app=io.github.sublet2000.LSearch
version=$(sed -n "s/^  version : '\(.*\)',/\1/p" "$src/meson.build")
public_key=$(gpg --export "$key" | base64 --wrap=0)
[ -n "$version" ] && [ -n "$public_key" ]

mkdir -p "$out"
flatpak build-sign --gpg-sign="$key" "$repo"
flatpak build-update-repo --title=LSearch --default-branch=stable --generate-static-deltas --gpg-sign="$key" "$repo"
cp -r "$repo" "$out/repo"

cat >"$out/lsearch.flatpakrepo" <<EOF
[Flatpak Repo]
Title=LSearch
Url=$url/repo/
Homepage=https://github.com/sublet2000/lsearch
Comment=File search for Linux
Description=The Flatpak repository of LSearch
Icon=$url/icon.svg
DefaultBranch=stable
GPGKey=$public_key
EOF

cat >"$out/lsearch.flatpakref" <<EOF
[Flatpak Ref]
Title=LSearch
Name=$app
Branch=stable
Url=$url/repo/
SuggestRemoteName=lsearch
IsRuntime=false
RuntimeRepo=https://dl.flathub.org/repo/flathub.flatpakrepo
GPGKey=$public_key
EOF

cp "$src/data/$app.svg" "$out/icon.svg"
mkdir "$out/help"
yelp-build html -o "$out/help" "$src/help/C"
# The workflow compares it with the version in the source, to see if there is something to publish
echo "$version" >"$out/version.txt"

cat >"$out/index.html" <<EOF
<!DOCTYPE html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>LSearch</title>
<link rel="icon" href="icon.svg">
<style>
:root { color-scheme: light dark }
body { font: 1rem/1.5 system-ui, sans-serif; max-width: 42rem; margin: 3rem auto; padding: 0 1rem }
pre { padding: .75rem 1rem; overflow-x: auto; border: 1px solid GrayText; border-radius: .5rem }
</style>
<h1><img src="icon.svg" alt="" width="48" height="48"> LSearch $version</h1>
<p>Fast file search for Linux, a fork of FSearch.</p>
<h2>Install</h2>
<pre>flatpak install $url/lsearch.flatpakref</pre>
<p>This also adds the repository, so LSearch is updated together with your other Flatpaks.
Or add only the repository, to find LSearch in your software center:</p>
<pre>flatpak remote-add --if-not-exists lsearch $url/lsearch.flatpakrepo</pre>
<p><a href="help/">Help</a> · <a href="https://github.com/sublet2000/lsearch">Source code</a></p>
</html>
EOF
