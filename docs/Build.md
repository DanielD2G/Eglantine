# Building Eglantine

> [!WARNING]
> This guide is intended for developers ONLY. If you are not a developer or packager, you are unlikely to receive support.

Eglantine only targets Android on arm64 (`arm64-v8a`). Guest code runs natively through NCE, with dynarmic's arm64 JIT as the fallback. The build is a cross-build driven by Gradle, which runs CMake and the Android NDK; it is developed on an Apple Silicon Mac.

## Dependencies

See [Deps.md](Deps.md). In short: the Android SDK with NDK `28.2.13676358` and CMake `3.31.5` (the versions `src/android/app/build.gradle.kts` asks for), a JDK 17 or newer, Git, Python 3, and `glslang` on the host to compile the Vulkan shaders (`brew install glslang`).

## Clone

```sh
git clone https://github.com/notsapinho/Eglantine.git
cd Eglantine
```

## Building with Android Studio

1. Start Android Studio and choose `Open`.
2. Select the `Eglantine/src/android` directory.
3. In `Build > Select Build Variant`, choose `mainlineRelWithDebInfo` (or `mainlineRelease`).
4. Build with `Build > Make Project`, or run it on a device with `Run > Run 'app'`.

## Building from a terminal

```sh
export ANDROID_SDK_ROOT=$HOME/Library/Android/sdk
export ANDROID_HOME=$ANDROID_SDK_ROOT
cd src/android
./gradlew assembleMainlineRelWithDebInfo
```

The APK lands in `src/android/app/build/outputs/apk/mainline/relWithDebInfo/`.

- `-PYUZU_ANDROID_ARGS="-D..."` passes extra options to CMake, for example `-DENABLE_WERROR=OFF`. See [Options.md](Options.md).
- `-PappId=<id>` changes the application id.
- The other flavors are `genshinSpoof` and `legacy` (older GPUs such as the Snapdragon 865).

A full native build needs about 4-5 GB of disk: CPM downloads go to `.cache/cpm` at the repository root, and the native objects go to `src/android/app/.cxx` and `src/android/app/build`. Delete those two directories to get the space back.

## Debug tools

`-DENABLE_DEBUG_TOOLS=ON` also builds the Maxwell disassembler and SPIR-V/IR dumpers in [`tools`](../tools/README.md).
