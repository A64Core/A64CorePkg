#!/usr/bin/env bash
#
# Copyright (c) 2026, A64Core Contributors. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
EDK2_DIR="${SCRIPT_DIR}/ThirdParty/edk2"
BUILD_DIR="${SCRIPT_DIR}/Build"
CONF_DIR="${SCRIPT_DIR}/Conf"

detect_cpus() {
  if command -v nproc >/dev/null 2>&1; then
    nproc
  elif command -v sysctl >/dev/null 2>&1; then
    sysctl -n hw.ncpu
  else
    echo 4
  fi
}

detect_llvm_bin() {
  if [ -n "${CLANGDWARF_BIN:-}" ]; then
    echo "${CLANGDWARF_BIN%/}/"
    return
  fi

  local candidate
  for candidate in /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin; do
    if [ -x "${candidate}/clang" ] && [ -x "${candidate}/llvm-objcopy" ]; then
      echo "${candidate}/"
      return
    fi
  done

  if command -v clang >/dev/null 2>&1 && command -v llvm-objcopy >/dev/null 2>&1; then
    echo "$(dirname "$(command -v clang)")/"
    return
  fi

  echo "Error: LLVM toolchain (clang, lld, llvm-objcopy, llvm-ar) not found." >&2
  exit 1
}

ensure_submodules() {
  if [ ! -f "${EDK2_DIR}/edksetup.sh" ]; then
    git -C "${SCRIPT_DIR}" submodule update --init --depth 1 ThirdParty/edk2
  fi

  local sub
  local missing=()
  for sub in \
    BaseTools/Source/C/BrotliCompress/brotli \
    MdePkg/Library/MipiSysTLib/mipisyst \
    MdePkg/Library/BaseFdtLib/libfdt \
    MdePkg/Library/ArmTransferListLib/libtl; do
    if [ ! -e "${EDK2_DIR}/${sub}/.git" ]; then
      missing+=("${sub}")
    fi
  done

  if [ "${#missing[@]}" -gt 0 ]; then
    git -C "${EDK2_DIR}" submodule update --init --depth 1 "${missing[@]}"
  fi
}

ensure_basetools() {
  if [ ! -x "${EDK2_DIR}/BaseTools/Source/C/bin/GenFw" ]; then
    make -C "${EDK2_DIR}/BaseTools/Source/C" -j"$(detect_cpus)"
  fi
}

resolve_pkg_root() {
  if [ "$(basename "${SCRIPT_DIR}")" = "A64CorePkg" ]; then
    dirname "${SCRIPT_DIR}"
  else
    mkdir -p "${BUILD_DIR}/.pkgroot"
    ln -sfn "${SCRIPT_DIR}" "${BUILD_DIR}/.pkgroot/A64CorePkg"
    echo "${BUILD_DIR}/.pkgroot"
  fi
}

build_target() {
  local target="$1"
  local llvm_bin
  local pkg_root
  local ncpu

  ensure_submodules
  ensure_basetools

  llvm_bin="$(detect_llvm_bin)"
  pkg_root="$(resolve_pkg_root)"
  ncpu="$(detect_cpus)"

  export WORKSPACE="${SCRIPT_DIR}"
  export EDK_TOOLS_PATH="${EDK2_DIR}/BaseTools"
  export PACKAGES_PATH="${pkg_root}:${EDK2_DIR}"
  export CONF_PATH="${CONF_DIR}"
  export CLANGDWARF_BIN="${llvm_bin}"
  export PATH="${llvm_bin%/}:/opt/homebrew/bin:${PATH}"

  mkdir -p "${CONF_DIR}"
  cd "${WORKSPACE}"

  # edksetup.sh may reference unset variables under set -u.
  set +u
  # shellcheck disable=SC1091
  source "${EDK2_DIR}/edksetup.sh" BaseTools >/dev/null
  set -u

  # Always rebuild A64CorePkg objects so header layout changes under
  # Include/Library/*.h never leave stale .obj files with ABI mismatches.
  rm -rf "${BUILD_DIR}/A64CorePkg/${target}_CLANGDWARF/AARCH64/A64CorePkg"

  build \
    -a AARCH64 \
    -b "${target}" \
    -t CLANGDWARF \
    -p A64CorePkg/A64CorePkg.dsc \
    -n "${ncpu}"

  echo "Built (${target}):"
  echo "  ${BUILD_DIR}/A64CorePkg/${target}_CLANGDWARF/AARCH64/Bootstrap.efi"
  echo "  ${BUILD_DIR}/A64CorePkg/${target}_CLANGDWARF/AARCH64/A64Core.efi"
  echo "  ${BUILD_DIR}/A64CorePkg/${target}_CLANGDWARF/AARCH64/AcApfsDxe.efi"
}

run_host_tests() {
  if [ ! -f "${EDK2_DIR}/MdePkg/Include/Base.h" ]; then
    git -C "${SCRIPT_DIR}" submodule update --init --depth 1 ThirdParty/edk2
  fi

  local host_arch
  local edk_arch
  local cc
  local test_out="${BUILD_DIR}/Tests"
  local extra_cflags=()

  if [ -n "${TEST_CFLAGS:-}" ]; then
    # shellcheck disable=SC2206
    extra_cflags=(${TEST_CFLAGS})
  fi

  host_arch="$(uname -m)"
  case "${host_arch}" in
    arm64|aarch64) edk_arch="AArch64" ;;
    x86_64|amd64)  edk_arch="X64" ;;
    *)
      echo "Error: Unsupported host architecture for unit tests: ${host_arch}" >&2
      exit 1
      ;;
  esac

  cc="${CC:-clang}"
  mkdir -p "${test_out}"

  echo "Running AcConfigurationLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcConfigurationLib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcConfigurationLibTest.c" \
    "${SCRIPT_DIR}/Library/AcConfigurationLib/PlistXml.c" \
    "${SCRIPT_DIR}/Library/AcConfigurationLib/AcConfiguration.c" \
    -o "${test_out}/AcConfigurationLibTest"
  "${test_out}/AcConfigurationLibTest"

  echo "Running AcApfsLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcApfsLib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcApfsLibTest.c" \
    "${SCRIPT_DIR}/Library/AcApfsLib/ApfsChecksum.c" \
    "${SCRIPT_DIR}/Library/AcApfsLib/ApfsBtree.c" \
    "${SCRIPT_DIR}/Library/AcApfsLib/ApfsContainer.c" \
    "${SCRIPT_DIR}/Library/AcApfsLib/ApfsFs.c" \
    -o "${test_out}/AcApfsLibTest"
  "${test_out}/AcApfsLibTest"

  echo "Running AcImg4LibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcImg4Lib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcImg4LibTest.c" \
    "${SCRIPT_DIR}/Library/AcImg4Lib/Img4Asn1.c" \
    "${SCRIPT_DIR}/Library/AcImg4Lib/Img4Lzss.c" \
    "${SCRIPT_DIR}/Library/AcImg4Lib/Img4Lzfse.c" \
    -o "${test_out}/AcImg4LibTest"
  "${test_out}/AcImg4LibTest"

  echo "Running AcMachoLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcMachoLib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcMachoLibTest.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoParse.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoLoad.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoPatch.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoKext.c" \
    -o "${test_out}/AcMachoLibTest"
  "${test_out}/AcMachoLibTest"

  echo "Running AcAcpiLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcAcpiLib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcAcpiLibTest.c" \
    "${SCRIPT_DIR}/Library/AcAcpiLib/AcpiCore.c" \
    "${SCRIPT_DIR}/Library/AcAcpiLib/AcpiTables.c" \
    "${SCRIPT_DIR}/Library/AcAcpiLib/AcpiAml.c" \
    -o "${test_out}/AcAcpiLibTest"
  "${test_out}/AcAcpiLibTest"

  echo "Running AcAdtLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${SCRIPT_DIR}/Library/AcAdtLib" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcAdtLibTest.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtTree.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtBinary.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtPlatform.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtCpu.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtArmIo.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtPcie.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtFromAcpi.c" \
    -o "${test_out}/AcAdtLibTest"
  "${test_out}/AcAdtLibTest"

  echo "Running AcHandoffLibTest..."
  "${cc}" -Wall -Wextra -Werror -O2 -fshort-wchar ${extra_cflags[@]+"${extra_cflags[@]}"} \
    -I"${SCRIPT_DIR}/Include" \
    -I"${EDK2_DIR}/MdePkg/Include" \
    -I"${EDK2_DIR}/MdePkg/Include/${edk_arch}" \
    "${SCRIPT_DIR}/Tests/AcHandoffLibTest.c" \
    "${SCRIPT_DIR}/Library/AcHandoffLib/HandoffLayout.c" \
    "${SCRIPT_DIR}/Library/AcHandoffLib/HandoffSlbounce.c" \
    "${SCRIPT_DIR}/Library/AcHandoffLib/HandoffTrustCache.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoParse.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoLoad.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoPatch.c" \
    "${SCRIPT_DIR}/Library/AcMachoLib/MachoKext.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtTree.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtBinary.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtPlatform.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtCpu.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtArmIo.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtPcie.c" \
    "${SCRIPT_DIR}/Library/AcAdtLib/AdtFromAcpi.c" \
    -o "${test_out}/AcHandoffLibTest"
  "${test_out}/AcHandoffLibTest"
}

clean_build() {
  rm -rf "${BUILD_DIR}" "${CONF_DIR}"
  echo "Cleaned Build/ and Conf/."
}

detect_clang_format() {
  if [ -n "${CLANG_FORMAT:-}" ]; then
    echo "${CLANG_FORMAT}"
    return
  fi

  local candidate
  for candidate in /opt/homebrew/opt/llvm/bin/clang-format /usr/local/opt/llvm/bin/clang-format; do
    if [ -x "${candidate}" ]; then
      echo "${candidate}"
      return
    fi
  done

  if command -v clang-format >/dev/null 2>&1; then
    command -v clang-format
    return
  fi

  echo "Error: clang-format not found." >&2
  exit 1
}

run_format() {
  local mode="$1"
  local cf
  local files=()
  local dir
  local f

  cf="$(detect_clang_format)"

  for dir in Application Include Library Platform Tests; do
    if [ -d "${SCRIPT_DIR}/${dir}" ]; then
      while IFS= read -r f; do
        files+=("${f}")
      done < <(find "${SCRIPT_DIR}/${dir}" -type f \( -name '*.c' -o -name '*.h' \) | sort)
    fi
  done

  if [ "${#files[@]}" -eq 0 ]; then
    echo "No C/H source files found."
    return
  fi

  if [ "${mode}" = "check" ]; then
    "${cf}" --dry-run --Werror "${files[@]}"
    echo "Format check: PASS (${#files[@]} files)"
  else
    "${cf}" -i "${files[@]}"
    echo "Formatted ${#files[@]} files."
  fi
}

usage() {
  echo "Usage: $0 [debug|release|all|test|fmt|fmt-check|clean]"
}

CMD="${1:-debug}"
case "${CMD}" in
  debug|DEBUG)
    build_target DEBUG
    ;;
  release|RELEASE)
    build_target RELEASE
    ;;
  all|ALL)
    build_target DEBUG
    build_target RELEASE
    ;;
  test)
    run_host_tests
    ;;
  fmt)
    run_format apply
    ;;
  fmt-check)
    run_format check
    ;;
  clean)
    clean_build
    ;;
  -h|--help|help)
    usage
    ;;
  *)
    usage >&2
    exit 1
    ;;
esac
