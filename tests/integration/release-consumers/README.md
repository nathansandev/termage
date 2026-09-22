# Release consumer fixtures

The consumer suite builds the generated Termage bundle from a temporary
workspace. It covers direct C and C++ compilation, CMake `add_subdirectory`,
and a Rust path dependency without a parent path component.

Run it from the repository root with:

```sh
env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false \
  bash tests/integration/release-consumers/run.sh
```

The script generates `thirdparty/termage` under `mktemp`, builds every binary
there, runs the C, C++, and CMake consumers, runs Rust tests, and performs a
Rust build. Its temporary workspace is removed on exit.
