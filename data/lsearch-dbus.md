# D-Bus interface of LSearch

Other programs can search the index of the running app on the session bus. It isn't started for that: use
`lsearch-cli`, which reads the saved index if the app isn't running.

| | |
|---|---|
| Bus name | `io.github.sublet2000.LSearch`, or `io.github.sublet2000.LSearch.instance_NAME` for a separate instance |
| Object | `/io/github/sublet2000/LSearch`, or `/io/github/sublet2000/LSearch/instance_NAME` |
| Interface | `io.github.sublet2000.LSearch1` |

## Methods

`Search(s term, a{sv} options) → (u total, aas rows)`
: Searches like the search entry of the app. `total` is the number of all results, `rows` has one list of texts for each
  returned result, with the chosen columns. Returns 1,000 results unless there's a `limit`, and never more than 100,000.
  Bytes in file names which aren't UTF-8 are replaced.

`Export(s term, a{sv} options) → (u total, h output)`
: The same without a limit and with the exact file names. `output` is a file with the text `lsearch-cli` would print.

`UpdateIndex()`
: Starts to scan all folders and returns immediately.

## Options

All of them are optional and have the same meaning as the options of `lsearch-cli`, see `man lsearch-cli`.

| Name | Type | Default |
|---|---|---|
| `columns` | `s`, comma separated | `full-path` |
| `filter` | `s`, name of a filter in the app | |
| `sort` | `s`, name of a column | `name` |
| `limit`, `offset` | `x`, `i` or `u` | no limit, 0 |
| `descending`, `match-case`, `match-path`, `whole-word`, `ignore-accents`, `regex` | `b` | `false` |
| `format` (only `Export`) | `s`: `txt`, `null`, `csv` or `efu` | `txt` |
| `header` (only `Export`) | `b` | `false` |

## Properties

`State` (`s`: `loading`, `scanning` or `idle`), `NumFiles` (`u`) and `NumFolders` (`u`). There's no signal when they
change.

## Errors

`io.github.sublet2000.LSearch1.Error.NotReady`: the app has just been started and has no index yet.
`org.freedesktop.DBus.Error.InvalidArgs`: an option, column or filter doesn't exist.

## Example

```sh
gdbus call --session --dest io.github.sublet2000.LSearch --object-path /io/github/sublet2000/LSearch \
    --method io.github.sublet2000.LSearch1.Search 'ext:pdf' "{'columns': <'name,size'>, 'limit': <10>}"
```
