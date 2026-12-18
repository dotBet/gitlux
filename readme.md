
# GitLux

**Illuminate any repository.** Multi-language source code graphs, forged in pure C.

`gitlux` parses your Git history and source files into a single, navigable dependency graph—no language-specific runtime or bloated indexer required. Point it at a repo, trace how files and symbols connect across languages, and move fast.

## Why GitLux?

- **Any Language:** Analyze polyglot repositories under one unified graph model.
- **Native Speed:** Written in C for minimal overhead and blazing-fast indexing.
- **Git-Aware:** Understands repository structure and history directly from `.git`.
- **Zero Friction:** One small binary. No daemons, no JVM, no configuration maze.

## Quick Start

```bash
gitlux build ./path/to/repo
gitlux query --node "main"
```

On Windows, when running from the CMake build directory, invoke the executable
with its local path:

```powershell
.\gitlux.exe --help
.\gitlux.exe build C:\path\to\repo
.\gitlux.exe query --repo C:\path\to\repo --node "main"
```

To install `gitlux.exe` into a user-writable bin directory:

```powershell
cmake --install build --prefix C:\Tools\GitLux
& C:\Tools\GitLux\bin\gitlux.exe --help
```

The build command indexes tracked files and loose Git commit objects and stores
the graph in `.gitlux/graph.bin` inside the repository. Run `gitlux build` again
to rebuild the graph after repository changes.

Build output reports repository discovery, Git commits, source files as they are
opened, extracted symbols and imports, and a final node/edge summary.

Example JSON output:

```bash
gitlux query --node "main" --format json
```

## Output Formats & Graph Model

GitLux represents any polyglot repository as a single typed graph:

- **Nodes:** `file`, `dir`, `symbol` (functions, types, classes), `commit`, `author`
- **Edges:** `defines`, `calls`, `imports`, `contains`, `modified_by`, `co_changed_with`

Export the graph to whatever fits your workflow:

| Format | Flag | Best For |
| :--- | :--- | :--- |
| **JSON / NDJSON** | `--format json` | Piping into scripts, `jq`, or web visualizers |
| **Graphviz DOT** | `--format dot` | Quick architectural diagrams (`dot -Tsvg`) |
| **CSV** | `--format csv` | Bulk loading into DuckDB, SQLite, or Pandas |
| **Compact Binary** | `--format bin` | Fast incremental reloads on large repos |

## How It Works

1. **Git Walk:** Reads repository layout, commit history, and file diffs directly from `.git` without spawning a shell subprocess.
2. **Parse & Extract:** Scans tracked source files across languages using lightweight lexers / pluggable parsers to pull out symbols, definitions, and imports.
3. **Graph Build:** Deduplicates nodes, resolves cross-file edges, and writes the unified graph straight to memory or disk.

## Build & Install

### Requirements
- A C11-compatible compiler (`gcc` or `clang`)
- `make` or `cmake` (3.16+)
- zlib development headers and library

### Build from Source

```bash
git clone [https://github.com/dotBet/GitLux.git](https://github.com/dotBet/GitLux.git)
cd GitLux
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
sudo cmake --install build
```

For Windows with CMake and MinGW, configure with your compiler and zlib paths:

```powershell
cmake -S . -B build -G Ninja `
  -DCMAKE_C_COMPILER=C:/path/to/gcc.exe `
  -DZLIB_INCLUDE_DIR=C:/path/to/zlib/include `
  -DZLIB_LIBRARY=C:/path/to/zlib/lib/libz.a
cmake --build build
ctest --test-dir build --output-on-failure
```

## MVP Status

The initial implementation includes:

- `gitlux build [repository]`
- `gitlux query --node <name> [--repo <repository>] [--format json]`
- Typed file, directory, symbol, commit, and author nodes
- Definition, import, contains, modified-by, and co-change edges
- A lightweight C/C++, Python, JavaScript/TypeScript, Rust, Go, and Java lexer
- Persistent graph indexes and JSON query output

### MVP Limitations

- Loose Git objects are supported; packed-object repositories require an external
  zlib-backed packed-object implementation.
- Linked worktrees and submodules are not special-cased.
- Git index versions 2 and 3 are supported; version 4 is rejected explicitly.
- Parsing is lexical and does not provide type-aware or IDE-grade symbol resolution.
- Graph export is currently JSON; the compact binary and Graphviz/DOT formats
  remain planned output options.

## Roadmap
Direct .git repository walk
Incremental re-indexing based on HEAD commit delta
Pluggable tree-sitter backend option for deeper AST accuracy
Native DuckDB / Parquet export
Co-change heatmaps from git commit history
Core graph engine in C11

## Non-Goals
Not a full LSP: GitLux trades live IDE-grade type checking for speed, simplicity, and zero-config polyglot coverage.
No background daemon: It runs as a single CLI invocation, writes the graph, and exits.