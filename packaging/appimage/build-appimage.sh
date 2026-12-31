#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build a portable AppImage for AirMeter (recommended host: Ubuntu 24.04 for broad glibc compatibility).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

VERSION="${VERSION:-1.0.1}"
BUILD_DIR="${BUILD_DIR:-${REPO_ROOT}/build/appimage}"
APPDIR="${APPDIR:-${REPO_ROOT}/AppDir}"
OUT_DIR="${OUT_DIR:-${REPO_ROOT}/dist}"
LINUXDEPLOY="${LINUXDEPLOY:-linuxdeploy}"
QMAKE="${QMAKE:-}"

if ! command -v "${LINUXDEPLOY}" >/dev/null 2>&1 && [[ ! -x "${LINUXDEPLOY}" ]]; then
    echo "Error: linuxdeploy not found (${LINUXDEPLOY}). Set LINUXDEPLOY=/path/to/linuxdeploy." >&2
    exit 1
fi

rm -rf "${APPDIR}"
mkdir -p "${APPDIR}" "${OUT_DIR}"

# Build with the native capture helper embedded and RPATH=$ORIGIN/libs so AirMeter
# can stage the helper + its libnl/libpcap libs out of the FUSE mount for pkexec.
cmake -S "${REPO_ROOT}" -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBEXECDIR=lib \
    -DAIRMETER_BUILD_TESTS=OFF \
    -DAIRMETER_BUILD_HELPER=ON \
    -DAIRMETER_APPIMAGE_HELPER_RPATH=ON
cmake --build "${BUILD_DIR}"
DESTDIR="${APPDIR}" cmake --install "${BUILD_DIR}"

# Remove Polkit policy from AppDir (AppImages cannot install system polkit policies;
# pkexec still prompts via the standard desktop authentication dialog).
rm -rf "${APPDIR}/usr/share/polkit-1"

# Copy the helper's non-base runtime libraries (libnl-3, libnl-genl-3, libpcap) alongside it
# so the staged helper runs under pkexec (which strips LD_LIBRARY_PATH) across all Linux distros.
HELPER_BIN="${APPDIR}/usr/lib/airmeter/airmeter-capture-helper"
HELPER_LIBS_DIR="${APPDIR}/usr/lib/airmeter/libs"
mkdir -p "${HELPER_LIBS_DIR}"

while IFS= read -r line; do
    soname="$(awk '{print $1}' <<<"${line}")"
    libpath="$(awk '{print $3}' <<<"${line}")"
    if [[ -n "${libpath}" && -f "${libpath}" ]]; then
        case "${soname}" in
            libnl-3.so*|libnl-genl-3.so*|libpcap.so*)
                cp -L "${libpath}" "${HELPER_LIBS_DIR}/${soname}"
                chmod 0755 "${HELPER_LIBS_DIR}/${soname}"
                ;;
        esac
    fi
done < <(ldd "${HELPER_BIN}")

echo "Bundled capture helper libs:"
ls -lh "${HELPER_LIBS_DIR}"
echo "Verifying capture helper loads with empty LD_LIBRARY_PATH:"
LD_LIBRARY_PATH="" ldd "${HELPER_BIN}"
LD_LIBRARY_PATH="" "${HELPER_BIN}" --version

# Render 256x256 PNG icon for broad AppImage/launcher integration.
if command -v rsvg-convert >/dev/null 2>&1; then
    mkdir -p "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
    rsvg-convert -w 256 -h 256 \
        "${REPO_ROOT}/packaging/desktop/io.github.nextbtop.AirMeter.svg" \
        -o "${APPDIR}/usr/share/icons/hicolor/256x256/apps/io.github.nextbtop.AirMeter.png"
fi

if [[ -n "${QMAKE}" ]]; then
    export QMAKE
fi
export LINUXDEPLOY_OUTPUT_VERSION="${VERSION}"
export APPIMAGE_EXTRACT_AND_RUN=1

(
    cd "${OUT_DIR}"
    "${LINUXDEPLOY}" \
        --appdir "${APPDIR}" \
        --desktop-file "${APPDIR}/usr/share/applications/io.github.nextbtop.AirMeter.desktop" \
        --icon-file "${APPDIR}/usr/share/icons/hicolor/scalable/apps/io.github.nextbtop.AirMeter.svg" \
        --plugin qt \
        --output appimage
)

echo "AppImage created in ${OUT_DIR}:"
ls -lh "${OUT_DIR}"/*.AppImage
