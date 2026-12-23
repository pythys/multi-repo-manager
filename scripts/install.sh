#!/usr/bin/env sh
set -eu

REPO_BASE_URL="${MRM_BASE_URL:-https://github.com/pythys/multi-repo-manager}"
PROJECT_NAME="mrm"
DEFAULT_BIN_DIR="$HOME/.local/bin"

usage() {
  cat <<'EOF'
Usage: install.sh --version <version> [--bin-dir <dir>]

Options:
  --version   Release version, with or without a leading v (required)
  --bin-dir   Install directory (optional, default: ~/.local/bin)
  -h, --help  Show this help message
EOF
}

die() {
  printf '%s\n' "error: $*" >&2
  exit 1
}

VERSION=""
BIN_DIR="$DEFAULT_BIN_DIR"

while [ "$#" -gt 0 ]; do
  case "$1" in
    --version)
      shift
      [ "$#" -gt 0 ] || die "missing value for --version"
      VERSION="$1"
      ;;
    --bin-dir)
      shift
      [ "$#" -gt 0 ] || die "missing value for --bin-dir"
      BIN_DIR="$1"
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "unknown argument: $1"
      ;;
  esac
  shift
done

VERSION="${VERSION#v}"
[ -n "$VERSION" ] || die "--version is required"

if command -v sha256sum >/dev/null 2>&1; then
  sha256() { sha256sum; }
elif command -v shasum >/dev/null 2>&1; then
  sha256() { shasum -a 256; }
else
  die "sha256sum or shasum is required"
fi

if command -v curl >/dev/null 2>&1; then
  download() { curl -fsSL "$1" -o "$2"; }
elif command -v wget >/dev/null 2>&1; then
  download() { wget -qO "$2" "$1"; }
else
  die "curl or wget is required"
fi

OS_NAME="$(uname -s | tr '[:upper:]' '[:lower:]')"
case "$OS_NAME" in
  darwin) OS_NAME="darwin" ;;
  linux) OS_NAME="linux" ;;
  *) die "unsupported os: $OS_NAME" ;;
esac

ARCH_NAME="$(uname -m)"
case "$ARCH_NAME" in
  x86_64|amd64) ARCH_NAME="amd64" ;;
  arm64|aarch64) ARCH_NAME="arm64" ;;
  *) die "unsupported arch: $ARCH_NAME" ;;
esac

ASSET_NAME="${PROJECT_NAME}_${VERSION}_${OS_NAME}_${ARCH_NAME}.tar.gz"
DOWNLOAD_URL="${REPO_BASE_URL}/releases/download/v${VERSION}"

TMP_DIR="$(mktemp -d)"
cleanup() {
  rm -rf "$TMP_DIR"
}
trap cleanup EXIT INT TERM

DOWNLOAD_PATH="$TMP_DIR/$ASSET_NAME"
SUMS_PATH="$TMP_DIR/SHA256SUMS"

for FILE_NAME in SHA256SUMS "$ASSET_NAME"; do
  download "$DOWNLOAD_URL/$FILE_NAME" "$TMP_DIR/$FILE_NAME" ||
    die "cannot download $DOWNLOAD_URL/$FILE_NAME"
done

EXPECTED_SUM="$(awk -v name="$ASSET_NAME" \
  '$2 == name || $2 == "*" name { print $1 }' "$SUMS_PATH")"
[ -n "$EXPECTED_SUM" ] || die "no checksum for $ASSET_NAME in SHA256SUMS"

ACTUAL_SUM="$(sha256 < "$DOWNLOAD_PATH" | awk '{ print $1 }')"
[ "$ACTUAL_SUM" = "$EXPECTED_SUM" ] || die "checksum mismatch for $ASSET_NAME"

tar -xzf "$DOWNLOAD_PATH" -C "$TMP_DIR"

BIN_PATH="$TMP_DIR/bin/$PROJECT_NAME"
if [ ! -f "$BIN_PATH" ]; then
  die "expected $PROJECT_NAME binary at bin/"
fi

mkdir -p "$BIN_DIR"

if command -v install >/dev/null 2>&1; then
  install -m 755 "$BIN_PATH" "$BIN_DIR/$PROJECT_NAME"
else
  cp "$BIN_PATH" "$BIN_DIR/$PROJECT_NAME"
  chmod 755 "$BIN_DIR/$PROJECT_NAME"
fi

printf '%s\n' "Installed $PROJECT_NAME to $BIN_DIR/$PROJECT_NAME"

SHELL_NAME="$(basename "${SHELL:-}")"
PROFILE_FILE="$HOME/.profile"
case "$SHELL_NAME" in
  zsh) PROFILE_FILE="$HOME/.zshrc" ;;
  bash)
    if [ "$OS_NAME" = "darwin" ]; then
      PROFILE_FILE="$HOME/.bash_profile"
    else
      PROFILE_FILE="$HOME/.bashrc"
    fi
    ;;
esac

NEEDS_PATH=0
case ":$PATH:" in
  *":$BIN_DIR:"*) ;;
  *) NEEDS_PATH=1 ;;
esac

NEEDS_COMPLETION=0
case "$SHELL_NAME" in
  zsh|bash) NEEDS_COMPLETION=1 ;;
esac

if [ "$NEEDS_PATH" -eq 1 ] || [ "$NEEDS_COMPLETION" -eq 1 ]; then
  printf '\n%s\n' "To complete setup, run:"
  printf '%s\n' "cat >> \"$PROFILE_FILE\" <<'SETUP_EOF'"

  if [ "$NEEDS_PATH" -eq 1 ]; then
    printf '%s\n' "export PATH=\"$BIN_DIR:\$PATH\""
  fi

  if [ "$NEEDS_COMPLETION" -eq 1 ]; then
    printf '%s\n' "source <($PROJECT_NAME completion $SHELL_NAME)"
  fi

  printf '%s\n' "SETUP_EOF"
  printf '\n%s\n' "Then restart your shell: exec \$SHELL"
fi
