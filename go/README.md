# Go

## Background

Go was designed at Google beginning in 2007 by Robert Griesemer, Rob Pike, and
Ken Thompson, and was announced publicly in 2009. Go 1.0 was released in 2012.
The language emphasizes a straightforward toolchain and built-in support for
concurrent programs.

## Strengths

- Fast compilation and a compact language specification
- Goroutines and channels make many concurrent services approachable
- The standard library provides strong support for networking, HTTP, and tools
- A common formatter and integrated build, test, and module commands

## Trade-offs

- Garbage collection is convenient but does not offer C-style manual control
  over object lifetime
- Abstraction and generic programming facilities are more limited than in some
  other compiled languages
- Runtime and binary size can be a concern in constrained environments
- Concurrency primitives do not remove the need to reason about races,
  cancellation, and resource limits

## Starter

```sh
go run .
go test ./...
go vet ./...
```

## Project sequence

1. Command-line utility with subcommands and tests
2. Log and structured-data parser
3. Bounded worker pool with cancellation
4. Local system information collector
5. HTTP service with timeouts and graceful shutdown
6. Compare goroutine-based and thread-based workloads
