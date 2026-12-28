# Rust

## Background

Rust began as a personal project by Graydon Hoare in 2006 and was later
sponsored by Mozilla. Rust 1.0, the first stable release, arrived in 2015.
It was designed for systems programming with strong compile-time guarantees
around memory safety and concurrency.

## Strengths

- Ownership and borrowing help prevent many memory errors without a garbage
  collector
- Algebraic data types and exhaustive matching make states and errors explicit
- Cargo provides an integrated build, dependency, formatting, and test workflow
- Useful for systems software where predictable resource control matters

## Trade-offs

- Ownership and lifetime rules take time to learn and can make some designs
  harder to express
- Compilation and initial project setup can be heavier than for small C or Go
  programs
- Interoperability with existing C APIs often requires careful `unsafe` code
- The ecosystem and language are evolving; library and platform support varies
  by domain

## Starter

```sh
cargo run
cargo test
cargo fmt --check
```

## Project sequence

1. Command-line argument and error-handling exercises
2. Binary file parser with bounds-checked reads
3. Thread-safe work queue
4. A small Unix process monitor
5. A loopback-only network service using a well-maintained crate
6. Compare a C implementation with a safe Rust implementation
