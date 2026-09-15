# Convenience wrapper for building and running the showpng samples.
# Not a build system — the C library itself is built by CMake (build/).
#
# Usage:
#   make c-sample-run     # build + run the C sample (default IMG/COLS)
#   make parity           # cross-language byte-parity check (all 4 langs)
#   make help             # list all targets
#
# Overridable variables:
#   IMG  ?= samples/data/chicky_512.png   # image path (repo-root relative)
#   COLS ?= 40                            # render width in columns
#   TERMAGE_PROTOCOL                      # passed through from the environment

IMG  ?= samples/data/chicky_512.png
COLS ?= 40

.PHONY: lib c-sample-build c-sample-run cpp-sample-build cpp-sample-run rust-sample-build rust-sample-run go-sample-build go-sample-run parity help

# Configure (if needed) and build libtermage.a via CMake. No-op when up to date.
lib:
	test -f build/CMakeCache.txt || cmake -B build
	cmake --build build -j

# Build the C showpng sample -> build/showpng_c
c-sample-build: lib
	cc -std=c17 -Wall -Iinclude samples/c/showpng.c build/libtermage.a -lm -o build/showpng_c

# Run the C sample: build/showpng_c $(IMG) $(COLS)
c-sample-run: c-sample-build
	build/showpng_c $(IMG) $(COLS)

# Build the C++ showpng sample -> build/showpng_cpp
cpp-sample-build: lib
	g++ -std=c++20 -Wall -Iinclude -Ibindings/cpp/include samples/cpp/showpng.cpp build/libtermage.a -lm -o build/showpng_cpp

# Run the C++ sample: build/showpng_cpp $(IMG) $(COLS)
cpp-sample-run: cpp-sample-build
	build/showpng_cpp $(IMG) $(COLS)

# Build the Rust showpng example (workdir bindings/rust)
rust-sample-build:
	cd bindings/rust && cargo build -q -p termage --example showpng

# Run the Rust sample (workdir bindings/rust; IMG is repo-root relative -> ../../$(IMG))
rust-sample-run: rust-sample-build
	cd bindings/rust && cargo run -q -p termage --example showpng -- ../../$(IMG) $(COLS)

# Build the Go showpng sample -> build/showpng_go (workdir samples/go/showpng)
# The Go binding links the installed library via pkg-config; stage an install
# from the existing build tree first.
go-sample-build: lib
	cmake --install build --prefix build/stage >/dev/null
	cd samples/go/showpng && PKG_CONFIG_PATH="$(CURDIR)/build/stage/lib/pkgconfig" LD_LIBRARY_PATH="$(CURDIR)/build/stage/lib" $(HOME)/.local/bin/go build -o ../../../build/showpng_go .

# Run the Go sample: build/showpng_go $(IMG) $(COLS)
go-sample-run: go-sample-build
	LD_LIBRARY_PATH="$(CURDIR)/build/stage/lib" build/showpng_go $(IMG) $(COLS)

# Cross-language byte-parity check: all 4 langs x 8 scenarios
parity:
	bash tools/parity-showpng.sh

# List all targets
help:
	@echo "Targets:"
	@echo "  lib          - configure (if needed) and build libtermage.a via CMake"
	@echo "  c-sample-build - build the C showpng sample -> build/showpng_c"
	@echo "  c-sample-run   - run the C sample: build/showpng_c \$$(IMG) \$$(COLS)"
	@echo "  cpp-sample-build - build the C++ showpng sample -> build/showpng_cpp"
	@echo "  cpp-sample-run   - run the C++ sample: build/showpng_cpp \$$(IMG) \$$(COLS)"
	@echo "  rust-sample-build - build the Rust showpng example (cargo, workdir bindings/rust)"
	@echo "  rust-sample-run   - run the Rust sample: cargo run --example showpng -- ../../\$$(IMG) \$$(COLS)"
	@echo "  go-sample-build - build the Go showpng sample -> build/showpng_go"
	@echo "  go-sample-run   - run the Go sample: build/showpng_go \$$(IMG) \$$(COLS)"
	@echo "  parity       - cross-language byte-parity check (all 4 langs x 8 scenarios)"
	@echo "  help         - list all targets"
	@echo "Variables: IMG (default: $(IMG)), COLS (default: $(COLS)), TERMAGE_PROTOCOL (env)"