#!/bin/sh
# usage: bundle.sh <module.so> <vst3 dir> <name> <arch> <stamp>
set -e
dir="$2/$3.vst3/Contents/$4"
mkdir -p "$dir"
# Replace by rename so a running host keeps its mapping of the old file.
cp "$1" "$dir/.$3.so.tmp"
mv "$dir/.$3.so.tmp" "$dir/$3.so"
touch "$5"
