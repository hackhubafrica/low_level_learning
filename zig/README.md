# Zig

## Background

Zig was started by Andrew Kelley in 2015 as a systems programming language and
toolchain project. It is an actively evolving language rather than a
long-established platform with a settled ecosystem, so language and build
system details can change between releases.

## Strengths

- Gives the programmer explicit control of allocation and error handling
- Provides compile-time execution and useful C interoperability
- The compiler can target multiple platforms, which makes cross-compilation a
  central use case
- Aims for transparent low-level behavior without requiring a C-compatible
  syntax model

## Trade-offs

- The language, standard library, and build APIs are still changing
- Smaller ecosystem and fewer mature third-party libraries than C, Rust, or Go
- Explicit allocation puts more responsibility on the programmer
- Documentation and examples may need to be matched to the installed Zig
  version

## Starter

The starter uses the direct compiler interface to avoid coupling the first
exercise to a version-specific build API:

```sh
zig run src/main.zig
mkdir -p build
zig build-exe src/main.zig -femit-bin=build/hello
```

## Project sequence

1. Integer representation and compile-time exercises
2. Allocator-backed dynamic array with failure paths
3. Binary file reader with explicit bounds checks
4. Small command-line utility with deterministic allocation
5. Cross-compile a program for another supported target
6. Compare a small C library interface with Zig's C interoperability
