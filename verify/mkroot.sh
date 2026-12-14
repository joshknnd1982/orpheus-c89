#!/bin/sh
# mkroot.sh ORPHEUS_INSTALL_DIR ROOT
# Builds the lower-case mirror the reference harness expects: ROOT/orpheus
# holds a copy of the install (a3s.dll, language/, sfx/...) with every
# file and directory name in lower case.  ROOT stands for C:\.
set -e
src=$1; root=$2
mkdir -p "$root/windows" "$root/orpheus"
cp -r "$src"/. "$root/orpheus/"
cd "$root/orpheus"
find . -depth -mindepth 1 | while read -r p; do
  d=$(dirname "$p"); b=$(basename "$p"); l=$(echo "$b" | tr 'A-Z' 'a-z')
  [ "$b" = "$l" ] || mv "$p" "$d/$l"
done
