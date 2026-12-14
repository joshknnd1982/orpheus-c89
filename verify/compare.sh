#!/bin/sh
# compare.sh ROOT TEXTFILE [-R rate] [pos:param=value ...]
# Speaks TEXTFILE with the original DLL (reference harness) and with the
# library's command line tool and compares PCM and marks.
root=$1; text=$2; shift 2
rate=22050
if [ "$1" = "-R" ]; then rate=$2; shift 2; fi
here=$(dirname "$0")
"$here/harness/ref" -r "$root" -D "$root/orpheus/a3s.dll" -R $rate -m /tmp/orp_ref_marks.txt speak /tmp/orp_ref.raw "$text" "$@" >/dev/null || exit 2
"$here/../orpheus" -d "$root/orpheus" -r $rate -o /tmp/orp_new.raw -m /tmp/orp_new_marks.txt -f "$text" "$@" || exit 2
if cmp -s /tmp/orp_ref.raw /tmp/orp_new.raw && cmp -s /tmp/orp_ref_marks.txt /tmp/orp_new_marks.txt; then
  echo "identical ($(wc -c < /tmp/orp_ref.raw) bytes)"
else
  echo "DIFFERENT"; exit 1
fi
