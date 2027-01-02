#!/bin/sh
# Checks everything the help says about the search syntax with real files and the command line program.
#
#     test_search_syntax.sh <path of the lsearch-cli program> <path of the lsearch program>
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
mkdir -p "$files" "$XDG_CONFIG_HOME/lsearch"
cd "$files"
umask 022

# file <path> <size> [<date>]
file() {
    mkdir -p "$(dirname "$1")"
    truncate -s "$2" "$1"
    touch -d "${3:-2010-01-01 12:00}" "$1"
}
file docs/report.txt 100 '2020-05-10 08:30:15'
file docs/Report.pdf 2000000 '2020-06-01'
file docs/Notes.txt 3000 '2021-12-31 23:59:59'
file docs/.secret.conf 10
file 'docs/my folder/"quote".txt' 50000
file copy/report.txt 100 '2019-01-01'
file code/.git/config 20
file pictures/my_car.jpg 500000
file pictures/cart.jpg 500001
file pictures/Crème.odt 20000000
file pictures/backup.tar.gz 300000000
file animals/king 1
file animals/kong 1
file animals/kiing 1
file dates/today 5 now
file dates/yesterday 5 yesterday
file dates/old 0 '1990-07-01'
mkdir nothing
printf 'eggs, a shopping list and\nint main\n' >docs/list.md
printf '\211PNG\r\n\032\n\000\000\000\rIHDR\000\000\001\054\000\000\000\310\010\006\000\000\000' >pictures/wide.png
printf 'GIF89a\310\000\054\001\367\000\000' >pictures/tall.gif
touch -d '2010-01-01 12:00' docs/list.md pictures/wide.png pictures/tall.gif
chmod 755 animals/king
chmod 600 animals/kong

cat >"$XDG_CONFIG_HOME/lsearch/lsearch.conf" <<CONFIG
[Database]
folder_1_active=true
folder_1_path=$files
index_access_time=true
index_creation_time=true
index_owner=true
index_permissions=true
CONFIG
"$app" --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }

status=0
# finds <search> <names of the results in any order, separated by |>
finds() {
    actual=$("$cli" -c name "$1" 2>"$home/errors" | LC_ALL=C sort | tr '\n' '|')
    expected=$(printf '%s' "$2" | tr '|' '\n' | LC_ALL=C sort | tr '\n' '|')
    if [ "${actual%|}" != "${expected%|}" ] || [ -s "$home/errors" ]; then
        printf 'FAILED: %s\n    expected %s\n    found    %s\n' "$1" "$expected" "$actual"
        cat "$home/errors"
        status=1
    fi
}

# Operators
finds 'report txt' 'report.txt|report.txt'
finds 'report AND pdf' Report.pdf
finds 'report && pdf' Report.pdf
finds 'king OR kong' 'king|kong'
finds 'king | kong' 'king|kong'
finds 'king || kong' 'king|kong'
finds 'king|kong' ''
finds 'report !txt' Report.pdf
finds 'report NOT txt' Report.pdf
finds '(king | report) !pdf !txt' king
finds 'pdf | king !king' Report.pdf
finds '(pdf | king) !king' Report.pdf

# Escaping
finds '"my folder"' 'my folder'
finds 'my\ folder' 'my folder'
finds '\"quote\"' '"quote".txt'
finds 'nocase:"NOT"' 'Notes.txt|nothing'
finds 'note\(' ''

# Wildcards
finds 'k?ng' 'king|kong'
finds 'k*ng' 'king|kong|kiing'
finds '*.pdf' Report.pdf
finds '*port*' 'report.txt|report.txt|Report.pdf'

# Modifiers
finds 'case:Report' Report.pdf
finds 'case:report' 'report.txt|report.txt'
finds 'nocase:REPORT' 'report.txt|report.txt|Report.pdf'
finds 'exact:report.pdf' Report.pdf
# Upper case letters match the case by default
finds 'REPORT' ''
finds 'exact:report' ''
finds 'nopath:animals/king' ''
finds 'file:my' my_car.jpg
finds 'files:my' my_car.jpg
finds 'folder:my' 'my folder'
finds 'folders:my' 'my folder'
finds 'path:animals' 'animals|king|kong|kiing'
finds 'nopath:animals' animals
finds '/animals/' 'king|kong|kiing'
finds 'file:regex:".+\.pdf$"' Report.pdf
finds 'file:regex:\.pdf$' Report.pdf
finds 'file:regex:^cart\.\w+$' cart.jpg
finds 'my\ car' ''
finds 'my\ folder' 'my folder'
finds 'regex:^k.ng$' 'king|kong'
finds 'noregex:^k.ng$' ''
finds 'ww:car' my_car.jpg
finds 'wholeword:car' my_car.jpg
finds 'noww:car' 'my_car.jpg|cart.jpg'
finds 'nowholeword:car' 'my_car.jpg|cart.jpg'
finds 'startwith:my' 'my folder|my_car.jpg'
finds 'startswith:my' 'my folder|my_car.jpg'
finds 'endwith:.tar.gz' backup.tar.gz
finds 'endswith:ing' 'king|kiing|nothing'
finds 'noaccents:creme' Crème.odt
finds 'nodiacritics:creme' Crème.odt
finds 'accents:creme' ''
finds 'diacritics:creme' ''
finds 'accents:crème' Crème.odt
finds 'case:(Report | Notes)' 'Report.pdf|Notes.txt'

# Folders and what's in them
finds 'child:config' .git
finds 'child:ext:pdf' docs
finds 'child:(ext:jpg size:>500kb)' pictures
finds 'childfile:my' pictures
finds 'childfolder:my' docs
finds 'childfolder:.git' code
finds 'childcount:1' 'copy|code|.git|my folder'
finds 'childfilecount:1' 'copy|.git|my folder'
finds 'childfilecount:<=1' "$files|nothing|code|copy|.git|my folder"
finds 'childfoldercount:1' 'code|docs'
finds 'childfoldercount:5..20' "$files"
finds 'empty:' nothing
# The name of a root is its path
finds 'depth:0' "$files"
finds 'parents:3' '"quote".txt|config'
finds "parent:$files/animals" 'king|kong|kiing'
finds "parent:\"$files/docs/my folder\"" '"quote".txt'

# Names and sizes
finds 'len:4' 'king|kong|docs|copy|code|.git'
finds 'file:len:>12' backup.tar.gz
finds 'file:len:<4' old
finds 'len:=3' old
finds 'file:len:11..13' '"quote".txt|backup.tar.gz|.secret.conf'
finds 'ext:jpg;odt' 'my_car.jpg|cart.jpg|Crème.odt'
finds 'ext:JPG' 'my_car.jpg|cart.jpg'
finds 'case:ext:JPG' ''
finds 'case:ext:txt;PDF;jpg' 'report.txt|report.txt|Notes.txt|"quote".txt|my_car.jpg|cart.jpg'
finds 'ext:tar' ''
finds 'file:ext: folder:' ''
finds 'hidden:' '.secret.conf|.git'
finds 'hidden: ext:conf' .secret.conf
finds 'file:size:0' old
finds 'file:size:>20mb' backup.tar.gz
finds 'file:size:20Mb' Crème.odt
finds 'file:size:2M' Report.pdf
finds 'file:size:3k' Notes.txt
finds 'file:size:500000' my_car.jpg
finds 'file:size:>=500001 size:<2mb' cart.jpg
finds 'file:size:3kb..50KB' 'Notes.txt|"quote".txt'
finds 'file:size:100..3000 path:docs' 'report.txt|Notes.txt'
finds 'file:size:..1' 'old|king|kong|kiing'
finds 'file:size:0.1g..' ''
finds 'file:size:1g' ''
finds 'file:size:<1tb size:>100mb' backup.tar.gz
finds 'file:size:empty' old
finds 'file:size:small' '"quote".txt'
finds 'file:size:medium' 'my_car.jpg|cart.jpg'
finds 'file:size:large' Report.pdf
finds 'file:size:huge' Crème.odt
finds 'file:size:gigantic' backup.tar.gz

# Dates
finds 'file:dm:2020' 'report.txt|Report.pdf'
finds 'file:datemodified:2020' 'report.txt|Report.pdf'
finds 'file:dm:2020-05' report.txt
finds 'file:dm:2020-05-10' report.txt
finds 'file:dm:20-05-10' report.txt
finds 'file:dm:"2020-05-10 08"' report.txt
finds 'file:dm:"2020-05-10 08:30"' report.txt
finds 'file:dm:"2020-05-10 08:30:15"' report.txt
finds 'file:dm:"2020-05-10 08:30:16"' ''
finds 'file:dm:2021-12-31' Notes.txt
finds 'file:dm:<2000' old
finds 'file:dm:..2000' old
finds 'file:dm:2019..2020' 'report.txt|report.txt|Report.pdf'
finds 'file:dm:2019-01..2020-05' 'report.txt|report.txt'
finds 'file:dm:<=2020 dm:>=2020' 'report.txt|Report.pdf'
finds 'file:dm:>=2021 dm:<2022' Notes.txt
finds 'file:dm:>2021-06 dm:<2022' Notes.txt
finds 'file:dm:today' today
finds 'file:dm:yesterday' yesterday
finds 'file:dm:thisyear exact:today' today
finds 'file:dm:thishour' today
finds 'file:dm:last2days' yesterday
finds 'file:dm:lastfivedays' yesterday
finds 'file:dm:inthelast2days' yesterday
finds 'file:dm:prevtwodays' yesterday
finds 'file:dm:previoustwodays' yesterday
finds 'file:dm:past3days' 'today|yesterday'
finds 'file:dm:lastfiveweeks..yesterday exact:yesterday' yesterday
finds 'file:dm:nonsense' ''
finds 'exact:old dc:today' old
finds 'exact:old datecreated:thisyear' old
finds 'exact:old da:>1980' old
finds 'exact:old dateaccessed:<1980' ''
finds 'file:dr:today' ''
finds 'file:runcount:>0' ''
finds 'exact:old runcount:0' old

# Duplicates
finds 'file:dupe:' 'report.txt|report.txt'
finds 'file:report namepartdupe:' 'report.txt|report.txt|Report.pdf'
finds 'file:dupe: sizedupe:' 'report.txt|report.txt'
finds 'ext:jpg sizedupe:' ''
finds 'path:animals file: sizedupe:' 'king|kong|kiing'
finds 'path:docs file: dmdupe:' '.secret.conf|list.md|"quote".txt'
finds 'report !dupe:' Report.pdf

# Permissions and owners
finds 'perm:755 file:' king
finds 'perm:600' kong
finds 'file:perm:/111' king
finds 'file:perm:-711' king
finds "owner:$(id -un) exact:old" old
finds "owner:$(id -u) exact:old" old
finds "owner:nobody-else;$(id -u) exact:old" old
finds 'owner:nobody-else' ''

# What's in the files
finds 'ext:md content:"shopping list"' list.md
finds 'ext:md content:SHOPPING' ''
finds 'ext:md nocase:content:SHOPPING' list.md
finds 'ext:md case:content:Shopping' ''
finds 'ext:md ww:content:shop' ''
finds 'ext:md regex:content:"^int main"' list.md
finds 'ext:md content:missing' ''
finds 'file:contenttype:text path:docs size:<1kb !hidden:' 'list.md|report.txt'
finds 'path:pictures width:>200' wide.png
finds 'path:pictures height:>=300' tall.gif
finds 'path:pictures dimensions:300x200' wide.png
finds 'path:pictures bitdepth:32' wide.png
finds 'path:pictures orientation:landscape' wide.png
finds 'path:pictures orientation:portrait' tall.gif
finds 'path:pictures orientation:square' ''

# The number of results, in the order of the current sorting
finds 'ext:txt count:0' ''
finds 'animals/ count:2' 'kiing|king'

# Mistakes find nothing
finds 'nonsense:a' ''
finds 'size:abc' ''
finds 'regex:"("' ''

# Names which aren't valid text
printf a >"$files/$(printf 'bro\377ken')"
"$app" --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }
finds bro "$(printf 'bro\377ken')"
finds 'bro?ken' ''
touch "$files/$(printf 'two\nlines.log')"
"$app" --update-database >"$home/log" 2>&1 || { cat "$home/log"; exit 1; }
finds '*.log' "$(printf 'lines.log|two')"

exit $status
