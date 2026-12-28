# Low-Level Learning

A practical lab for learning compiled languages and applying them to systems
programming, operating systems, networking, and security engineering.

> Use networking and security exercises only on systems you own or have
> explicit permission to test.

## Language tracks

Each track has its own source, toolchain instructions, language background,
trade-offs, and project sequence:

- [`c/`](./c/README.md) — C foundations and close-to-the-metal programming
- [`rust/`](./rust/README.md) — memory-safe systems programming
- [`go/`](./go/README.md) — concurrency, networking, and practical systems tools
- [`zig/`](./zig/README.md) — explicit low-level control and cross-compilation

The original [`CppProjects/`](./CppProjects/) folder contains earlier C/C++
exercises and networking experiments. New language-specific work should go in
the corresponding track above.

## Toolchains

Install the toolchain for the track you want to work on:

| Track | Toolchain |
|---|---|
| C | `clang` or `gcc`, plus `make` |
| Rust | `rustc` and `cargo` |
| Go | `go` |
| Zig | `zig` |

Build and run the starter in a track's README. For example:

```sh
make -C c run
(cd rust && cargo run)
(cd go && go run .)
(cd zig && zig run src/main.zig)
```

Generated executables and build output should stay untracked.

## Shared learning sequence

1. Language syntax, toolchain, formatting, and testing
2. Data representation, memory, errors, and resource lifetime
3. Files, processes, command-line tools, and operating-system interfaces
4. Threads, concurrency, and synchronization
5. Networking and protocol implementations in controlled environments
6. Performance measurement, debugging, and cross-compilation
7. Larger systems projects, with kernel development only after the required
   operating-system and architecture fundamentals

The language tracks are not a ranking. Each makes different trade-offs; the
project goal is to understand those trade-offs by implementing and comparing
similar programs in more than one language.
