# Dependencies

Eglantine is built for Android arm64 only, from a macOS (Apple Silicon) host. You need:

* The **[Android SDK](https://developer.android.com/studio)** (Android Studio installs it to `~/Library/Android/sdk`), with:
  * **NDK `28.2.13676358`**
  * **CMake `3.31.5`**
* A **JDK** 17 or newer (Android Studio bundles one)
* **[Git](https://git-scm.com/)**
* **[Python 3](https://www.python.org/downloads/)** 3.10+, used to fetch externals
* **glslang** on the host, to compile the Vulkan shaders: `brew install glslang`

## Externals

Every library is downloaded and built by [CPM](https://github.com/cpm-cmake/CPM.cmake/) for Android (`CPMUTIL_FORCE_BUNDLED=ON`), cached in `.cache/cpm`. See [CPMUtil.md](CPMUtil.md) and `cpmfile.json`. They include:

* [Boost](https://www.boost.org/), [fmt](https://fmt.dev/), [lz4](http://www.lz4.org), [nlohmann\_json](https://github.com/nlohmann/json), [zlib](https://www.zlib.net/), [zstd](https://facebook.github.io/zstd/), [Opus](https://opus-codec.org/), [enet](http://enet.bespin.org/)
* [OpenSSL](https://www.openssl.org/source/) and FFmpeg, as prebuilt Android binaries
* Vulkan: [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers), [Vulkan-Utility-Libraries](https://github.com/KhronosGroup/Vulkan-Utility-Libraries), [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator), [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers), [sirit](https://github.com/eden-emulator/sirit)
* [oaknut](https://github.com/merryhime/oaknut), the arm64 assembler dynarmic and NCE use
* [libadrenotools](https://github.com/bylaws/libadrenotools), for custom Adreno drivers
* [SimpleIni](https://github.com/brofield/simpleini), [cubeb](https://github.com/mozilla/cubeb), [SDL3](https://www.libsdl.org/), [frozen](https://github.com/serge-sans-paille/frozen)
* [httplib](https://github.com/yhirose/cpp-httplib) and [cpp-jwt](https://github.com/arun11299/cpp-jwt), if `ENABLE_WEB_SERVICE` or `ENABLE_UPDATE_CHECKER` is on
* [Catch2](https://github.com/catchorg/Catch2), if `YUZU_TESTS` or `DYNARMIC_TESTS` is on
