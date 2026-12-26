# Changelog

Release notes for Termage are listed in reverse chronological order.

## [0.3.1] — 2026-12-26

### Added

- Add C animation and Go video playback examples.
- Add a guide for animation playback, video rendering and terminal surfaces.

### Changed

- Update the Go module path to `github.com/davidson-nathan/termage/bindings/go`.
- Install from GitHub source archives.
- Standardize native SDK and npm release asset names.

### Fixed

- Correct Go module paths and version detection for the new repository.
- Update package repository references for Python, Node.js and Rust.

## [0.3.0] — 2026-12-23

### Added

- Add Python CFFI and Node.js Node-API bindings with animation and surface APIs.
- Add placement padding, layer selection, capability reporting, and surface occlusions.
- Add rendering and detection benchmark suites.
- Add TUI integration and expanded binding documentation.

### Changed

- Bump shared-library ABI to 3 for updated configuration and placement layouts.
- Replace `z_index` with `termage_layer` and `termage_surface_protect`
  with `termage_surface_set_occlusions`.
- Reuse rendering state and optimize Kitty payload handling.
- Consolidate release validation and publish the tested npm package through CI.
- Align package versions and include the changelog in release bundles.

### Fixed

- Correct SIXEL clearing, padded placement, and animation redraw behavior.
- Preserve supported animated image sources in iTerm2.
- Check CPU and OS support before selecting AVX2 scaling.
- Improve macOS compatibility and cross-platform packaging.

## [0.2.0] — 2026-12-13

### Added

- Add embedded terminal surfaces for caller-paced rendering, placement, cursor control, and cleanup.
- Add bounded frame streaming, nonblocking sources, queue policies, and reusable renderer sessions.
- Add BlockFit and Dot-cell renderers with configurable color depth and dithering.
- Add Kitty animation capability probing, partial frame updates, optional zlib transport, and double buffering.
- Add terminal pixel geometry support for image placement.
- Add a source installer and deterministic release bundles for supported bindings.

### Changed

- Derive release versions from Git metadata and track the shared-library ABI series separately from release versions.
- Split C++ and Go bindings into feature-specific modules.
- Reorganize integration, rendering, installation, and contributor documentation.
- Improve compiler and linker portability through feature checks.
- Expand ABI, cross-language, protocol, and release consumer validation.

### Fixed

- Harden size calculations and allocation limits across image decoding, animation, scaling, and streaming.
- Improve cursor handling, output buffering, and partial-write handling in rendering sessions.

## [0.1.0] — 2026-12-11

### Added

- Introduce the C terminal image rendering library and C++20, Rust, and Go bindings.
- Detect and render Kitty, iTerm2, and SIXEL graphics with a half-block fallback.
- Add PNG, JPEG, WebP, and GIF decoding, plus optional SVG decoding.
- Add animation playback, JPEG EXIF orientation, and vendor or system codec selection.
- Add AVX2 and NEON box downscaling with scalar fallback.
- Add CMake installation, pkg-config metadata, and release packaging.
- Add protocol conformance, codec parity, unit, and fuzz tests.
