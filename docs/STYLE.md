# Style guide (termage)

termage follows the DStyle family for internal C, the public C ABI, ownership,
and the C++ binding. This page is the in-repo pointer plus a condensed naming
table. The full rules live in the public DStyle repository on GitHub:
<https://github.com/nathansandev/dstyle>.

## Canonical DStyle documents

| Document | Scope | Link |
| --- | --- | --- |
| **DStyle-C** | Internal C23 implementation | [DStyle-C.md](https://github.com/nathansandev/dstyle/blob/main/DStyle-C.md) |
| **DStyle-C-ABI** | Public installed C17 header / symbols | [DStyle-C-ABI.md](https://github.com/nathansandev/dstyle/blob/main/DStyle-C-ABI.md) |
| **DStyle-C-Ownership** | Create/destroy, borrow vs transfer | [DStyle-C-Ownership.md](https://github.com/nathansandev/dstyle/blob/main/DStyle-C-Ownership.md) |
| **DStyle-Cpp** | C++20 binding surface | [DStyle-Cpp.md](https://github.com/nathansandev/dstyle/blob/main/DStyle-Cpp.md) |

Related (C++ ownership companion, not counted in the four core docs above):
[DStyle-Cpp-Ownership.md](https://github.com/nathansandev/dstyle/blob/main/DStyle-Cpp-Ownership.md).

Repo formatter: root [`.clang-format`](../.clang-format) (4 spaces, Allman braces,
pointer bind-right `Type *name`, preprocessor at column 0).

## Condensed naming table

| Layer | Rule | Examples |
| --- | --- | --- |
| **Public ABI** (header + exports) | `termage_` + `snake_case`; macros `TERMAGE_…`; enums `termage_*` / `TERMAGE_*` | `termage_context_create`, `TERMAGE_STATUS_OK` |
| **Internal C types / functions** | `PascalCase`; module-qualified `Module_Function` | `Context_Emit`, `Buffer_Append` |
| **Locals, parameters, fields** | `camelCase` | `writeFd`, `pixelCount` |
| **File-local static state** | `s_` + `camelCase` | `s_instanceCount` |
| **Constants (internal)** | `k_` + `camelCase` | `k_defaultTimeoutMs` |
| **Macros / include guards** | `UPPER_SNAKE_CASE` | `TERMAGE_H`, `TERMAGE_MAX_IMAGE_DIMENSION` |
| **Pointers** | bind right | `termage_context *ctx` |
| **Forbidden mix-ups** | No internal `snake_case` APIs; no public `PascalCase` symbols | — |

Public ABI details and nullability/status contracts: [api.md](api.md).
Ownership pairs and destroy-on-failed-init: DStyle-C-Ownership (link above).

## Platforms and CI (Decision D7)

| Target | Support | Verification |
| --- | --- | --- |
| **Linux** | First-class | GitHub Actions (`ubuntu-latest`) — build, test, ASan+UBSan, amalgamation, fuzz |
| **macOS** | First-class | GitHub Actions (`macos-latest`) — build + test matrix |
| **BSDs** (FreeBSD, OpenBSD, NetBSD, …) | Supported Unix targets | **Manual** per release (no BSD runner in CI yet) |
| **Windows** | **Not supported** | No `#ifdef _WIN32`; POSIX APIs used unguarded |

**CI provider (Decision D7, provisional):** GitHub Actions. Workflows live under
[`.github/workflows/`](../.github/workflows/). If the project moves to
self-hosted or another forge, adapt those YAML files; the CMake/ctest contract
stays the same.

## Language / toolchain baseline

- **Language:** internal C23 (`CMAKE_C_STANDARD 23`, extensions off); public
  installed headers remain C17 (see DStyle-C-ABI)
- **Primary compiler:** Clang with `-Wall -Wextra -Wpedantic` and
  `-Werror -Wconversion -Wshadow` when `TERMAGE_WARNINGS_AS_ERRORS=ON` (CI default)
- **Secondary:** gcc Ubuntu smoke job without `-Werror` (consumer portability)
- **C++ binding:** C++20, namespace `termage`, see DStyle-Cpp
