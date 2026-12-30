#!/usr/bin/env bash
# Downloads the pinned CEF binary distribution the Web Browser panel builds on
# (src/webbrowser/README.md). Usage: tools/fetch-cef.sh [destination]
# The default destination is build/cef; pass it to CMake as GRIDLINE_CEF_ROOT.
set -euo pipefail

CEF_VERSION="158.0.7+g8900448+chromium-158.0.8127.108"
CEF_BASE_URL="https://cef-builds.spotifycdn.com"

case "$(uname -m)" in
  arm64)
    CEF_PLATFORM="macosarm64"
    CEF_SHA1="2f7c88edad247ca465a96e1521fd48fdeb6ba677"
    ;;
  x86_64)
    CEF_PLATFORM="macosx64"
    CEF_SHA1=""
    ;;
  *)
    echo "Unsupported architecture: $(uname -m)" >&2
    exit 1
    ;;
esac

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CEF_DIR="${1:-${ROOT}/build/cef}"
DOWNLOAD_DIR="${ROOT}/build/cef_download"
ARCHIVE_NAME="cef_binary_${CEF_VERSION}_${CEF_PLATFORM}.tar.bz2"
ARCHIVE="${DOWNLOAD_DIR}/${ARCHIVE_NAME}"

if [[ -f "${CEF_DIR}/cmake/FindCEF.cmake" ]]; then
  echo "CEF already present at ${CEF_DIR}"
  exit 0
fi

mkdir -p "${DOWNLOAD_DIR}"

if [[ ! -f "${ARCHIVE}" ]]; then
  echo "Downloading ${ARCHIVE_NAME}..."
  curl -L --fail --retry 3 -o "${ARCHIVE}" "${CEF_BASE_URL}/${ARCHIVE_NAME}"
fi

if [[ -n "${CEF_SHA1}" ]]; then
  ACTUAL_SHA1="$(shasum -a 1 "${ARCHIVE}" | awk '{print $1}')"
  if [[ "${ACTUAL_SHA1}" != "${CEF_SHA1}" ]]; then
    echo "Checksum mismatch: expected ${CEF_SHA1}, got ${ACTUAL_SHA1}" >&2
    exit 1
  fi
else
  echo "warning: no pinned checksum for ${CEF_PLATFORM}, skipping verification" >&2
fi

mkdir -p "${CEF_DIR}"
tar -xjf "${ARCHIVE}" -C "${CEF_DIR}" --strip-components=1
echo "CEF extracted to ${CEF_DIR}"
