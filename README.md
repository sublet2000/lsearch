# LSearch

LSearch is a fork of [FSearch](https://github.com/cboxdoerfer/fsearch), a fast file search utility by Christian
Boxdörfer. The goal is to bring it level with voidtools Everything on Linux. It is written in C and uses GTK3.

LSearch has its own app ID and its own config, data and state folders (`lsearch`), so it can be installed next to FSearch
without touching FSearch's settings or index.

**Status:** early development, no releases yet.

## Supported setup

| Tested | Best effort |
|---|---|
| Fedora with KDE Plasma, on ext4 and btrfs | Other distributions, desktops and file systems |

## Command line

`lsearch-cli` searches the index without opening the app, e.g. `lsearch-cli -s size -d -n 10 -c size,full-path ext:iso`.
See `lsearch-cli --help` or `man lsearch-cli`.

## Build

You need a C compiler, Meson 0.45, gettext, itstool, GTK 3.24, GLib 2.72, PCRE2 10.21 and ICU 4.4. On Fedora:

```sh
sudo dnf install gcc meson gettext itstool libxml2 gtk3-devel pcre2-devel libicu-devel
meson setup build
ninja -C build
ninja -C build test
```

## Working with upstream

- Files and functions keep their `fsearch` names, so that changes from FSearch can still be merged.
- Help texts and translations still say FSearch in some places for the same reason.
- `copr/`, `debian/` and `snap/` are FSearch's packaging and do not build LSearch.
- Please report LSearch problems [here](https://github.com/sublet2000/LSearch/issues), not to FSearch.

## License

GPL-2.0-or-later, like FSearch.
