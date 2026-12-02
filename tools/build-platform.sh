#!/usr/bin/env bash
# Build native Android components in a private, freshly extracted OpenJDK tree.
set -euo pipefail
major=$1
work=$2
source_archive=$3
freetype_archive=$4
repo=$(cd "$(dirname "$0")/.." && pwd)
src="$work/openjdk"
tc="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64"
boot=${BOOT_JDK:-$JAVA_HOME}
jobs=${JOBS:-4}
mkdir -p "$src" "$work/freetype" "$work/include" "$work/link"
tar xf "$source_archive" -C "$src" --strip-components=1
tar xf "$freetype_archive" -C "$work/freetype" --strip-components=1

# git apply must see the source tree as its own root, including in a git checkout.
git -C "$src" init -q
# Each OpenJDK file has one patch owner, including the separately built libnet.
patches=("$repo/patches/port-$major.patch" "$repo/patches/platform-$major.patch")
overlap=$(for p in "${patches[@]}" "$repo/patches/$major.patch"; do
    git -C "$src" apply --numstat "$p" || exit 1
done | cut -f3- | sort | uniq -d)
if [[ -n $overlap ]]; then
    printf 'Android patches modify the same OpenJDK file:\n%s\n' "$overlap" >&2
    exit 1
fi
git -C "$src" apply --whitespace=nowarn "${patches[@]}"
for header in X11 fontconfig cups; do
    ln -s "${HOST_INCLUDE_DIR:-/usr/include}/$header" "$work/include/$header"
done
for lib in pthread rt thread_db; do "$tc/bin/llvm-ar" crs "$work/link/lib$lib.a"; done

cc="$tc/bin/aarch64-linux-android29-clang"
page_flags="-Wl,-z,max-page-size=16384"
(
    cd "$work/freetype"
    CC="$cc" AR="$tc/bin/llvm-ar" RANLIB="$tc/bin/llvm-ranlib" LDFLAGS="$page_flags" \
        ./configure --host=aarch64-linux-android --prefix="$work/ft" --disable-static \
        --without-zlib --without-bzip2 --without-png --without-harfbuzz
    make -j"$jobs"
    make install
)
cd "$src"
common=(--openjdk-target=aarch64-linux-android --with-boot-jdk="$boot" --with-conf-name=bamboo
    --with-jvm-variants=server --with-fontconfig-include="$work/include" --with-cups-include="$work/include"
    --with-alsa-include="$work/include" --with-freetype-include="$work/ft/include/freetype2"
    --with-freetype-lib="$work/ft/lib" --x-includes="$work/include" --x-libraries=/usr/lib)
if [[ $major == 8 ]]; then
    cp "$repo/src/android_aarch64.hpp" hotspot/src/cpu/aarch64/vm/
    cp "$repo/src/android_locale.h" jdk/src/solaris/native/java/lang/
    legacy="$work/tool8"
    "${ANDROID_NDK8_HOME:?set ANDROID_NDK8_HOME to NDK r10e}/build/tools/make-standalone-toolchain.sh" \
        --arch=arm64 --platform=android-21 --install-dir="$legacy"
    cat > "$legacy/devkit.info" <<'DEVKIT'
DEVKIT_NAME="Android ARM64"
DEVKIT_TOOLCHAIN_PATH="$DEVKIT_ROOT/aarch64-linux-android/bin"
DEVKIT_SYSROOT="$DEVKIT_ROOT/sysroot"
DEVKIT
    export PATH="$legacy/bin:$PATH"
    export CC="$legacy/bin/aarch64-linux-android-gcc" CXX="$legacy/bin/aarch64-linux-android-g++"
    flags="-I$work/include -DLE_STANDALONE -D__ANDROID__"
    bash configure "${common[@]}" --with-devkit="$legacy" --with-extra-cflags="$flags" \
        --with-extra-cxxflags="$flags" --with-extra-ldflags="-L$work/link -Wl,-z,common-page-size=16384,-z,max-page-size=65536,--enable-new-dtags" --disable-debug-symbols
    make CONF=bamboo JOBS="$jobs" jdk JDK_TARGET=classes
    # r10e's API 21 libc stub omits the public property getter. Link the JDK
    # against the API 29 stub, the minimum platform BambooLauncher supports.
    cp "$tc/sysroot/usr/lib/aarch64-linux-android/29/libc.so" "$legacy/sysroot/usr/lib/libc.so"
    make CONF=bamboo JOBS="$jobs" jdk
else
    cp "$repo/src/android_aarch64.hpp" src/hotspot/cpu/aarch64/
    cp "$repo/src/android_locale.h" src/java.base/unix/native/libjava/
    flags="-DANDROID -I$work/include -Wno-error=implicit-function-declaration -Wno-int-conversion"
    bash configure "${common[@]}" --enable-headless-only --disable-warnings-as-errors \
        --with-toolchain-type=clang --with-sysroot="$tc/sysroot" --with-native-debug-symbols=none \
        --with-jvm-features=-dtrace,-zero,-vm-structs,-epsilongc --with-extra-cflags="$flags" \
        --with-extra-cxxflags="$flags" --with-extra-ldflags="-L$work/link $page_flags -Wl,--undefined-version" \
        CC="$cc" CXX="$tc/bin/aarch64-linux-android29-clang++" AR="$tc/bin/llvm-ar" \
        NM="$tc/bin/llvm-nm" STRIP="$tc/bin/llvm-strip" OBJCOPY="$tc/bin/llvm-objcopy" \
        OBJDUMP="$tc/bin/llvm-objdump" READELF="$tc/bin/llvm-readelf" BUILD_CC=clang BUILD_CXX=clang++
    # These modules provide the native libraries in the pinned runtime images.
    modules=(java.base java.desktop java.instrument java.management jdk.management jdk.management.agent
             jdk.jdwp.agent java.rmi jdk.sctp jdk.net java.prefs java.security.jgss
             jdk.crypto.cryptoki jdk.security.auth)
    if [[ $major == 25 ]]; then modules+=(jdk.incubator.vector); fi
    make CONF=bamboo JOBS="$jobs" "${modules[@]/%/-libs}" launchers
fi
