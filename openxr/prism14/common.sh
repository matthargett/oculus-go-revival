# shellcheck shell=bash
# Host-local build dependencies are read-only.
: "${REPO:?Set REPO to an absolute path to oculus-go-revival}"
: "${HYPERXR:?Set HYPERXR to native/openxr-runtime in HyperXR}"
: "${JAVA_HOME:?Set JAVA_HOME}"
: "${BUILD_TOOLS:?Set BUILD_TOOLS}"
: "${ANDROID_JAR:?Set ANDROID_JAR}"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}"
: "${SHADER_TOOLS:?Set SHADER_TOOLS to a directory with glslc and spirv-val}"
if [[ -z ${TOOL:-} ]]; then
    toolchains=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
    TOOL=${toolchains[0]}
fi
export PATH="$JAVA_HOME/bin:$PATH" TOOL

# The first mask-7 submission alone cannot validate persistent eye targets.
# Share the startup check selection between clients.sh and verify.sh.
if [[ ${PACIFIC_VK_SPARE_REPLAY:-0} = 1 && -z ${PACIFIC_VK_STEREO_TEST+x} ]]; then
    export PACIFIC_VK_STEREO_TEST=1
fi

# A clean checkout does not require building or packaging any VrApi code.
local_key() {
    if [[ ! -f "$ks" ]]; then
        ks="$PWD/prism14-local.keystore"
        if [[ ! -f "$ks" ]]; then
            keytool -genkeypair -keystore "$ks" -alias prism -storepass android -keypass android \
                -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Prism 14 local debug"
        fi
    fi
}
