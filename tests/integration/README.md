# Integration tests

The integration suite checks the Termage bundle through direct C and C++
compilation, CMake `add_subdirectory`, and a Rust path dependency. It also tests
and builds the Go binding from a local Go module.

Run it from the repository root with:

```sh
env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false \
  bash tests/integration/test.sh
```

By default, the script generates `thirdparty/termage` in a temporary workspace.
Pass a bundle directory to check an already-built package instead. All test
artifacts are kept in a temporary workspace and removed on exit.
