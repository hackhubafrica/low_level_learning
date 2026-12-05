# Low-Level Learning

A hands-on repository for learning systems, networking, C, C++, and low-level computing concepts.

> Work in this repository is for learning and authorized testing only. Network tools must be used only on systems you own or have explicit permission to test.

## Repository layout

- `CppProjects/` — C and C++ exercises
- `CppProjects/networking/` — networking examples and diagnostics

## Getting started

Requirements:

- A C compiler (`clang` or `gcc`)
- A C++ compiler (`clang++` or `g++`)
- `make`
- Linux for socket examples

Build the basic examples:

```sh
make -C CppProjects
```

Build a single file:

```sh
clang -std=c17 -Wall -Wextra -Wpedantic CppProjects/hello.c -o build/hello
clang++ -std=c++17 -Wall -Wextra -Wpedantic CppProjects/networking/dns_lookup.cpp -o build/dns_lookup
```

Run built programs from the repository root:

```sh
./build/hello
```

## Learning plan

1. **C foundations** — variables, control flow, pointers, memory, and the standard library
2. **C++ foundations** — classes, RAII, templates, and the standard library
3. **Systems programming** — processes, files, signals, threads, and synchronization
4. **Operating-system concepts** — virtual memory, scheduling, filesystems, and devices
5. **Networking** — sockets, protocols, packet inspection, and network diagnostics
6. **Kernel development** — kernel architecture and environment setup, followed by small modules
7. **Security engineering** — defensive debugging, fuzzing, exploitation awareness, and remediation

## Contributing

Keep each example focused, compile cleanly with warnings enabled, and document any privilege or platform requirements in its source or comments. Do not commit binaries, build directories, credentials, captures, or secrets.
