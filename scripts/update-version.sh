#!/usr/bin/env sh
set -eu

usage() {
    cat <<'EOF'
Usage: update-version.sh <version>

Example:
    update-version.sh 1.2.3
EOF
}

die() {
    printf '%s\n' "error: $*" >&2
    exit 1
}

if [ "$#" -ne 1 ]; then
    usage
    exit 1
fi

INPUT_VERSION="$1"
case "$INPUT_VERSION" in
    v*) VERSION="${INPUT_VERSION#v}" ;;
    *) VERSION="$INPUT_VERSION" ;;
esac

expr "x$VERSION" : 'x[0-9]\{1,\}\.[0-9]\{1,\}\.[0-9]\{1,\}$' >/dev/null ||
    die "invalid version: $INPUT_VERSION"

ROOT_DIR="$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)"

update_install_command() {
    tmp_path="$1.tmp"
    awk -v version="$VERSION" \
        '/install\.sh/ { gsub(/--version[[:space:]]+[^[:space:]]+/, "--version " version) } { print }' \
        "$1" > "$tmp_path"
    mv "$tmp_path" "$1"
}

printf '%s\n' "$VERSION" > "$ROOT_DIR/VERSION"
update_install_command "$ROOT_DIR/README.md"
update_install_command "$ROOT_DIR/docs/install.md"
sed 's|docs/||g' "$ROOT_DIR/README.md" > "$ROOT_DIR/docs/index.md"

printf '%s\n' "Updated version to $VERSION"
