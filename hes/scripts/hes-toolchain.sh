# Source from a build or test script. Each override is a single executable or
# an absolute path, never a shell command. Do not override an explicit choice.
hes_select_tools() {
    local root host llvm prefix python_bin tool
    root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P) || return 1
    host=$(uname -s)
    # Resolve the caller's interpreter before adding any local tool shims.
    # A CI virtual environment must win over private/bin/python3.
    python_bin=
    if [[ -n ${PYTHON:-} ]]; then
        python_bin=$(command -v "$PYTHON") || { echo "PYTHON not found" >&2; return 2; }
    elif python3 -B -c 'import tomllib' 2>/dev/null; then
        python_bin=$(command -v python3) || return 2
    fi
    if [[ $host == Darwin ]]; then
        if [[ -z ${DEVELOPER_DIR:-} ]] && command -v xcode-select >/dev/null; then
            DEVELOPER_DIR=$(xcode-select -p) || return 1
            export DEVELOPER_DIR
        fi
        # Native simulations use the SDK compiler, even when the cross compiler
        # precedes it on PATH. CXX and CC remain overridable for CI.
        # Apple's /usr/bin shims select the active SDK. The executable
        # printed by xcrun --find alone does not set its sysroot.
        if [[ -x /usr/bin/clang++ && -x /usr/bin/clang ]]; then
            CXX=${CXX:-/usr/bin/clang++}
            CC=${CC:-/usr/bin/clang}
        fi
    fi
    CXX=${CXX:-clang++}
    CC=${CC:-clang}
    if [[ ${HES_TOOLS_ROOT:-} != "$root" ]]; then
        llvm=${HES_LLVM_BIN:-}
        if [[ -z $llvm && $host == Darwin ]] && command -v brew >/dev/null; then
            prefix=$(brew --prefix llvm 2>/dev/null) || prefix=
            if [[ -n $prefix && -d $prefix/bin ]]; then llvm=$prefix/bin; fi
        fi
        if [[ -n $llvm ]]; then
            [[ $llvm == /* && -d $llvm ]] || { echo 'Invalid HES_LLVM_BIN' >&2; return 2; }
            PATH="$llvm:$PATH"
        fi
        if [[ -d $root/private/bin ]]; then PATH="$root/private/bin:$PATH"; fi
        export PATH HES_TOOLS_ROOT="$root"
    fi
    python_bin=${python_bin:-python3}
    if ! "$python_bin" -B -c 'import sys,tomllib;sys.exit(not __debug__ or sys.version_info < (3,11))' 2>/dev/null; then
        echo 'Set PYTHON to a Python 3.11+ executable with assertions enabled' >&2
        return 2
    fi
    PYTHON=$(command -v "$python_bin") || return 2
    if [[ $PYTHON != /* ]]; then PYTHON="$PWD/$PYTHON"; fi
    export PYTHON
    # These values are inherited by every stage, including subprocesses which
    # change directory. Unset values use the original, checksum-pinned inputs.
    for tool in HES_M6_SEED HES_KERNELCACHE HES_SYSTEM_TRUST HES_D104_INPUT HES_SHIM_PYTHON HES_APP_SEED; do
        if [[ -n ${!tool:-} && ${!tool} != /* ]]; then
            echo "$tool must be an absolute path" >&2
            return 2
        fi
    done
    export HES_M6_SEED=${HES_M6_SEED:-$root/private/ufs-active.M6sKO1/external/hes-data.bin}
    export HES_APP_SEED=${HES_APP_SEED:-$root/private/ufs-active.9Jooys/d121-work/root.img}
    export HES_KERNELCACHE=${HES_KERNELCACHE:-$root/private/d12-work/mac17j}
    export HES_SYSTEM_TRUST=${HES_SYSTEM_TRUST:-$root/private/d105-work/system-trust.bin}
    export HES_D104_INPUT=${HES_D104_INPUT:-$root/private/d104-work}
    export HES_SHIM_PYTHON=${HES_SHIM_PYTHON:-$root/private/shim-test/bin/python}
}
hes_select_tools || return $?
unset -f hes_select_tools
