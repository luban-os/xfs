#!/usr/bin/env bash
# Builds the test programs as ok images for both processors: tools/ci/images.sh <out>
# gives <out>/<processor>/<program>.oke.
set -euo pipefail
out="$(mkdir -p "${1:?usage: images.sh <out>}" && cd "$1" && pwd)"
packages=(. plugins/data)    # a plugin is a package by itself, built as whoever installs it builds it
for arch in x86_64 aarch64; do
  mkdir -p "$out/$arch"
  for package in "${packages[@]}"; do
    (cd "$package" && mcpp test --no-run --target "$arch-openkal")
    # okplug, the program a plugin runs in apart from its host, is no test.
    find "$package/target/$arch-openkal" -path '*/bin/*.oke' ! -name okplug.oke -exec cp {} "$out/$arch/" \;
  done
  ls -l "$out/$arch"
done
