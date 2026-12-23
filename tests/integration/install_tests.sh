#!/usr/bin/env sh
set -eu

command -v curl >/dev/null 2>&1 || exit 77

SCRIPT="$(CDPATH='' cd -- "$(dirname -- "$0")/../.." && pwd)/scripts/install.sh"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

TAG_DIR="$WORK_DIR/release/releases/download/v1.2.3"
BIN_DIR="$WORK_DIR/bin"
TOOLS_DIR="$WORK_DIR/tools"
FAILURES=0

platform() {
  printf '%s_%s\n' "$(uname -s | tr '[:upper:]' '[:lower:]')" \
    "$(uname -m | sed 's/x86_64/amd64/;s/aarch64/arm64/')"
}

ASSET="mrm_1.2.3_$(platform).tar.gz"

checksum() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$@"
  else
    shasum -a 256 "$@"
  fi
}

publish() {
  rm -rf "$TAG_DIR" "$BIN_DIR" "$WORK_DIR/payload"
  mkdir -p "$TAG_DIR" "$WORK_DIR/payload/bin"
  printf '#!/bin/sh\necho fake mrm\n' > "$WORK_DIR/payload/bin/mrm"
  tar -czf "$TAG_DIR/$ASSET" -C "$WORK_DIR/payload" bin
  printf 'other\n' > "$TAG_DIR/other_$ASSET"
  (cd "$TAG_DIR" && checksum ./*.tar.gz | sed 's|\./||' > SHA256SUMS)
}

run_installer() {
  HOME="$WORK_DIR/home" SHELL=/bin/sh MRM_BASE_URL="file://$WORK_DIR/release" \
    sh "$SCRIPT" --bin-dir "$BIN_DIR" "$@" > "$WORK_DIR/output" 2>&1
}

fail() {
  printf '%s\n' "FAILED: $1"
  cat "$WORK_DIR/output"
  FAILURES=$((FAILURES + 1))
}

expect_installed() {
  name="$1"
  shift
  if ! run_installer "$@" || [ "$("$BIN_DIR/mrm")" != "fake mrm" ]; then
    fail "$name"
  fi
}

expect_refused() {
  name="$1"
  message="$2"
  if run_installer --version 1.2.3 || [ -e "$BIN_DIR/mrm" ] ||
    ! grep -q "$message" "$WORK_DIR/output"; then
    fail "$name"
  fi
}

publish
expect_installed "version without v" --version 1.2.3

publish
expect_installed "version with v" --version v1.2.3

publish
printf 'corrupted' >> "$TAG_DIR/$ASSET"
expect_refused "corrupted archive" "checksum mismatch for $ASSET"

publish
sed "/  $ASSET\$/d" "$TAG_DIR/SHA256SUMS" > "$WORK_DIR/sums"
mv "$WORK_DIR/sums" "$TAG_DIR/SHA256SUMS"
expect_refused "archive not listed in SHA256SUMS" "no checksum for $ASSET"

publish
rm "$TAG_DIR/SHA256SUMS"
expect_refused "release without SHA256SUMS" "cannot download .*SHA256SUMS"

publish
mkdir "$TOOLS_DIR"
for tool in awk basename cat chmod cp curl gzip install mkdir mktemp rm sh tar \
  tr uname; do
  tool_path="$(command -v "$tool")" && ln -s "$tool_path" "$TOOLS_DIR/$tool"
done
PATH_BEFORE="$PATH"
PATH="$TOOLS_DIR"
export PATH
run_installer --version 1.2.3 && status=0 || status=$?
PATH="$PATH_BEFORE"
if [ "$status" -eq 0 ] || [ -e "$BIN_DIR/mrm" ] ||
  ! grep -q "sha256sum or shasum is required" "$WORK_DIR/output"; then
  fail "no checksum tool"
fi

[ "$FAILURES" -eq 0 ]
