# Convenience wrapper for building and running the showpng samples.
# Not a build system — the C library itself is built by CMake (build/).
#
# Usage:
#   make c-sample-run     # build + run the C sample (default IMG/COLS)
#   make help             # list all targets
#
# Overridable variables:
#   IMG  ?= samples/data/chicky_512.png   # image path (repo-root relative)
#   COLS ?= 40                            # render width in columns
#   TERMAGE_PROTOCOL                      # passed through from the environment

IMG  ?= samples/data/chicky_512.png
COLS ?= 40
GO   ?= go

.PHONY: lib ci c-sample-build c-sample-run c-gallery-build c-gallery-run c-gallery-matrix cpp-sample-build cpp-sample-run cpp-test-build cpp-test-run rust-sample-build rust-sample-run go-amalgamation-sync go-version go-sample-build go-sample-run bundle release help

# Refresh version metadata and build libtermage.a via CMake.
lib:
	cmake -B build
	cmake --build build -j

# Run the main Linux CI gate locally before committing.
ci:
	cmake -B build/ci -G Ninja -DCMAKE_C_COMPILER=clang -DTERMAGE_WARNINGS_AS_ERRORS=ON
	cmake --build build/ci -j
	ctest --test-dir build/ci --output-on-failure
	scripts/abi-check.sh build/ci/libtermage.so
	python3 tools/check_docs.py
	python3 tools/check_snippets.py
	$(MAKE) go-amalgamation-sync
	bash scripts/check-go-amalgamation.sh
	g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp build/ci/libtermage.a -lm -o build/ci/showpng_cpp
	g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -Ibindings/cpp/include bindings/cpp/tests/api.cpp build/ci/libtermage.a -lm -o build/ci/termage_cpp_api
	build/ci/termage_cpp_api
	cd bindings/rust && cargo build --workspace && cargo test --workspace && cargo clippy --workspace --all-targets -- -D warnings
	$(MAKE) go-version
	cd bindings/go && env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false go vet -tags termage_version_generated ./...
	cd bindings/go && env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false go test -tags termage_version_generated ./...
	bash tests/fixtures/crosslang/run.sh build/ci

# Build the C showpng sample -> build/showpng_c
c-sample-build: lib
	cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm -o build/showpng_c

# Run the C sample: build/showpng_c $(IMG) $(COLS)
c-sample-run: c-sample-build
	build/showpng_c $(IMG) $(COLS)

# Build the C 4+2 gallery sample -> build/gallery_c
c-gallery-build: lib
	cc -std=c17 -Wall -Iinclude samples/c/gallery.c build/libtermage.a -lm -o build/gallery_c

# Run the C gallery with bundled sample photos. Omit both dimension variables
# to fit the terminal, or set both to size each tile canvas in cells.
GALLERY_COLS ?=
GALLERY_ROWS ?=

ifneq ($(filter c-gallery-run c-gallery-matrix,$(MAKECMDGOALS)),)
ifneq ($(strip $(GALLERY_COLS)),)
ifeq ($(strip $(GALLERY_ROWS)),)
$(error Set both GALLERY_COLS and GALLERY_ROWS, or leave both unset)
endif
else
ifneq ($(strip $(GALLERY_ROWS)),)
$(error Set both GALLERY_COLS and GALLERY_ROWS, or leave both unset)
endif
endif
GALLERY_DIMENSIONS := $(GALLERY_COLS) $(GALLERY_ROWS)
endif

c-gallery-run: c-gallery-build
	build/gallery_c \
		samples/data/building.jpg \
		samples/data/fruits.jpg \
		samples/data/chicky_512.png \
		samples/data/home.jpg \
		samples/data/butterfly.jpg \
		samples/data/gradient.png \
		$(GALLERY_DIMENSIONS)

# Run the gallery once for each cell-rendering strategy.
c-gallery-matrix: c-gallery-build
	@for strategy in blockfit dot-cell halfblock; do \
		echo "gallery strategy: $$strategy"; \
		TERMAGE_PROTOCOL=$$strategy build/gallery_c \
			samples/data/building.jpg \
			samples/data/fruits.jpg \
			samples/data/chicky_512.png \
			samples/data/home.jpg \
			samples/data/butterfly.jpg \
			samples/data/gradient.png \
			$(GALLERY_DIMENSIONS) || exit $$?; \
	done

# Build the C++ showpng sample -> build/showpng_cpp
cpp-sample-build: lib
	g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp build/libtermage.a -lm -o build/showpng_cpp

# Run the C++ sample: build/showpng_cpp $(IMG) $(COLS)
cpp-sample-run: cpp-sample-build
	build/showpng_cpp $(IMG) $(COLS)

# Build the C++ binding API test suite -> build/termage_cpp_api
cpp-test-build: lib
	g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -Ibindings/cpp/include \
		bindings/cpp/tests/api.cpp build/libtermage.a -lm -o build/termage_cpp_api

# Run the C++ binding tests (from repo root so fixture paths resolve)
cpp-test-run: cpp-test-build
	build/termage_cpp_api

# Build the Rust showpng example (workdir bindings/rust)
rust-sample-build:
	sh scripts/version.sh generate rust-module bindings/rust/termage-sys/src/version_generated.rs
	sh scripts/version.sh generate c-header include/termage_version_generated.h
	cd bindings/rust && cargo build -q -p termage --example showpng

# Run the Rust sample (workdir bindings/rust; IMG is repo-root relative -> ../../$(IMG))
rust-sample-run: rust-sample-build
	cd bindings/rust && cargo run -q -p termage --example showpng -- ../../$(IMG) $(COLS)

# Refresh the generated Go binding amalgamation.
go-amalgamation-sync:
	bash scripts/sync-go-amalgamation.sh

go-version:
	sh scripts/version.sh generate go-module bindings/go/version_generated.go
	sh scripts/version.sh generate c-header bindings/go/internal/native/termage_version_generated.h

# Build the Go showpng sample -> build/showpng_go (workdir samples/go/showpng)
# The Go binding compiles its committed amalgamation, so no CMake install or
# system library discovery is needed.
go-sample-build:
	$(MAKE) go-version
	mkdir -p build
	cd samples/go/showpng && env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false $(GO) build -tags termage_version_generated -o ../../../build/showpng_go .

# Run the Go sample: build/showpng_go $(IMG) $(COLS)
go-sample-run: go-sample-build
	env -u LD_LIBRARY_PATH build/showpng_go $(IMG) $(COLS)

# Generate the drop-in C, C++, and Rust bundle under dist/bundle.
bundle:
	python3 tools/make_release_bundle.py

# Build the complete local release archive set under dist/release.
release:
	TERMAGE_SOURCE_TAR=1 TERMAGE_SIGN=0 bash scripts/make-release.sh

# List all targets
help:
	@echo "Targets:"
	@echo "  ci           - run the main Linux CI build, tests, ABI, docs, and generated-Go checks"
	@echo "  lib          - refresh version metadata and build libtermage.a via CMake"
	@echo "  c-sample-build - build the C showpng sample -> build/showpng_c"
	@echo "  c-sample-run   - run the C sample: build/showpng_c \$$(IMG) \$$(COLS)"
	@echo "  c-gallery-build - build the C 4+2 gallery sample -> build/gallery_c"
	@echo "  c-gallery-run   - run the 4+2 gallery with bundled photos"
	@echo "  c-gallery-matrix - run the gallery with BlockFit, Dot-cell, and half-block"
	@echo "                     set both GALLERY_COLS and GALLERY_ROWS or neither"
	@echo "  cpp-sample-build - build the C++ showpng sample -> build/showpng_cpp"
	@echo "  cpp-sample-run   - run the C++ sample: build/showpng_cpp \$$(IMG) \$$(COLS)"
	@echo "  cpp-test-build - build the C++ binding API tests -> build/termage_cpp_api"
	@echo "  cpp-test-run   - run the C++ binding tests (repo-root fixtures)"
	@echo "  rust-sample-build - build the Rust showpng example (cargo, workdir bindings/rust)"
	@echo "  rust-sample-run   - run the Rust sample: cargo run --example showpng -- ../../\$$(IMG) \$$(COLS)"
	@echo "  go-amalgamation-sync - refresh the generated Go binding amalgamation"
	@echo "  go-sample-build - build the Go showpng sample -> build/showpng_go"
	@echo "  go-sample-run   - run the Go sample: build/showpng_go \$$(IMG) \$$(COLS)"
	@echo "  bundle          - generate the C, C++, and Rust bundle folder dist/bundle"
	@echo "  release         - build all local release archives under dist/release"
	@echo "  help         - list all targets"
	@echo "Variables: IMG (default: $(IMG)), COLS (default: $(COLS)), GALLERY_COLS and GALLERY_ROWS (set together), TERMAGE_PROTOCOL (env)"
