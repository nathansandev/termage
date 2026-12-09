# termage C++20 binding

The C++ binding is a header-only RAII layer over the frozen C ABI. It uses
move-only `Context`, `Image`, and `Animation` handles plus status-bearing
`Result<T>` values; no C++ exception is allowed to cross the C boundary.

Public consumers include the umbrella entry point:

```cpp
#include <termage/termage.hpp>
```

That header pulls in focused modules under `bindings/cpp/include/termage/`
(`abi`, `result`, `types`, `config`, `placement`, `image`, `animation`,
`context`). Keep `-I bindings/cpp/include` (or the vendored equivalent).

## Installed library

```sh
c++ -std=c++20 -I"$HOME/.local/include" app.cpp \
    -L"$HOME/.local/lib" -ltermage -lm -o app
```

The source project's CMake install places both the C headers and this
header-only C++ wrapper under the prefix's `include/` directory. To install a
release quickly, use the [installer](../../docs/build-install-package.md#install-and-link-termage).

## Vendored directory build

Generate the deterministic C amalgamation, then copy it and the C++ header
directory into the application:

```sh
python3 tools/amalgamate.py
mkdir -p third_party/termage/include
cp dist/termage.c dist/termage.h third_party/termage/
cp -r bindings/cpp/include/termage third_party/termage/include/
cc -std=c17 -Ithird_party/termage -c third_party/termage/termage.c -o termage.o
c++ -std=c++20 -Ithird_party/termage/include -Ithird_party/termage \
    app.cpp termage.o -lm -o app
```

`Animation` is bound to its creating `Context`. The wrapper tracks bound
animations and destroys them before the C context during normal scope teardown;
an explicitly released raw handle remains the caller's responsibility and must
be destroyed before its context. Images are independent caller-owned handles and
may outlive their context, but drawing requires a live context.
