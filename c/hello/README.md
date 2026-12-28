# C

## Background

C was developed by Dennis Ritchie at Bell Labs in the early 1970s, evolving
from earlier systems languages such as B. It became closely associated with
Unix and was standardized as ANSI C in 1989 (often called C89; the
corresponding ISO standard is C90).

## Strengths

- Small runtime and broad availability across operating systems and hardware
- Direct access to memory and operating-system interfaces
- A useful language for understanding data layout, pointers, and ABI boundaries
- Extensive use in kernels, embedded systems, compilers, and native libraries

## Trade-offs

- Manual memory and resource management require careful discipline
- Many invalid operations are not caught by the language or compiler
- Portability can be affected by undefined behavior, platform APIs, and
  implementation details
- Large codebases need conventions and tooling beyond what the language
  enforces

## Starter

Build and run from the repository root:

```sh
make -C c
make -C c run
```

Build with GCC instead of Clang:

```sh
make -C c CC=gcc
```

## Project sequence

1. Safe line-oriented calculator with input and overflow checks
2. Hex and binary inspection tool for integer representations
3. File-copy utility with explicit error handling
4. Arena allocator and tests for allocation boundaries
5. Small Unix process and pipe exercises
6. A simple event-driven TCP service on loopback

Prefer warnings, sanitizers, and tests for each step. Document any platform or
privilege requirements before adding them.
