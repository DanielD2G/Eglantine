# Notes for coding agents

Only what the docs and the code don't make obvious. Build instructions: [docs/Build.md](docs/Build.md).
Commit and PR conventions: [docs/Development.md](docs/Development.md).

## Testing on a device: time is the budget

Device runs are the slowest part of development: every run must earn its time.

- Before each run, decide the cheapest way to get the answer. Rebuild only what changed:
  `tools/android-push-native.sh` swaps in a new native library without Gradle or a reinstall,
  and only Kotlin, resources or manifest changes need a full APK. Go straight to the point you're
  testing, and filter the log to the subsystems involved.
- Make each run cover as much as it can.
- Don't build or run the test suite while iterating on the device. Run it once, before committing
  (next section).
- Write a script (wait, poll, capture, replay input) only once the flow has worked by hand and
  reaches the point the script waits for. A black screen, a crash or an early error means stop and
  read the log, never wait it out. Every wait exits early on a crash, a fatal log line or no new
  frames.
- Never wait more than 5 seconds for something to load, in a script, a `sleep` or a tool timeout.
  If it isn't there after 5 seconds, look at the log and the screen to see why instead of waiting
  longer.
- If a run shows nothing new, change the approach (more logging, a smaller repro) instead of
  repeating it.

## Check a change before committing

Build and run the Catch2 suite without the frontends (what `.github/workflows/tests.yml` runs):

```sh
cmake -S . -B build/tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DYUZU_TESTS=ON -DBUILD_TESTING=ON \
  -DENABLE_QT=OFF -DYUZU_CMD=OFF -DYUZU_ROOM=OFF -DYUZU_ROOM_STANDALONE=OFF
cmake --build build/tests --target tests --parallel
(cd build/tests && ctest --output-on-failure)
```

- `-Werror` is on: a new warning breaks the build.
- `src/tests/CMakeLists.txt` lists every test file by hand. A new test file that isn't added there
  is never compiled.
- The release workflow builds with `YUZU_TESTS=OFF`, so a green release build says nothing about
  the tests.
- Format only the files you touched: `clang-format -i -style=file:src/.clang-format <files>`.
  `tools/clang-format.sh` only covers `src/yuzu` and `src/qt_common`.
- New files need a license header: `.ci/license-header.sh`.

## Layering

`common` and `core` must not include from the frontends (`frontend_common`, `yuzu`, `qt_common`,
`yuzu_cmd`, `android`). Existing exceptions: the `core/hle/service` files that include
`frontend_common/firmware_manager.h` or `play_time_manager.h`, and `common/android`. Don't add more.

## Traps

- `LowerToMaxwell` in `src/shader_recompiler/frontend/ampere/lower_to_maxwell.h` is a single
  function of about 3,800 lines and the most-edited file in the repo. Its tests are
  `src/tests/video_core/ampere_*.cpp`: run them before committing a change there.
- Android JNI is bound by name: each `external fun` in a Kotlin class (`NativeLibrary`,
  `utils/NativeConfig`, `features/input/...`) must match a `Java_org_yuzu_yuzu_1emu_<package>_<Class>_<name>`
  function under `src/android/app/src/main/jni/`. A mismatch builds fine and only fails at runtime
  (`UnsatisfiedLinkError`). Rename both sides together.
- Work happens on `dev`. Every push to `main` builds and publishes a release.
