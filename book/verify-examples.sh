#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
COMPILER="$ROOT/c-compiler/build/aksum"
EXAMPLES_DIR="$ROOT/book/examples"

if [[ ! -x "$COMPILER" ]]; then
  echo "error: compiler not found at $COMPILER; run 'make -C c-compiler' first" >&2
  exit 2
fi

"$COMPILER" version
for source in "$EXAMPLES_DIR"/*.ኣክ; do
  [[ -e "$source" ]] || { echo "error: no .ኣክ examples found" >&2; exit 2; }
  echo "== CHECK: $source =="
  "$COMPILER" check "$source"
  output="/tmp/aksum-book-example-$$"
  echo "== BUILD: $source =="
  "$COMPILER" build "$source" -o "$output"
  echo "== RUN: $source =="
  "$output"
  rm -f "$output"
done

echo "All AKSUM book examples passed check, build, and execution."
