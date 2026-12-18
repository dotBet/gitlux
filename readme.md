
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
gitlux query --repo ./path/to/repo --node "main"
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

The build command indexes tracked files and Git history and stores the graph in
`.gitlux/graph.bin` inside the repository. Run `gitlux build` again after changes.
Tracked files are reparsed; history is reused when the cached HEAD is an ancestor
of the current HEAD. Otherwise, history is rebuilt.

To exclude folders from a build, repeat `--exclude` with repository-relative
directory paths:

```powershell
.\gitlux.exe build C:\path\to\repo --exclude tests --exclude src\generated
```

Paths are matched case-sensitively at directory boundaries. Exclusions apply to
tracked files and changed files in Git history, including co-change results.
Commit and author nodes remain, even for commits changing only excluded files.
Import names extracted from other files are unresolved text and may still refer
to excluded paths or appear as rows in the heatmap. Exclusions apply only to
that build and must be supplied again; builds with exclusions rebuild history
rather than reuse the cache.

Build output reports repository discovery, Git commits, source files as they are
opened, extracted symbols and imports, and a final node/edge summary.

Export a complete graph, filter a query, or produce a co-change matrix:

```bash
gitlux query --repo ./path/to/repo --node "main" --format json
gitlux export --repo ./path/to/repo --format ndjson
gitlux export --repo ./path/to/repo --format dot --output graph.dot
gitlux heatmap --repo ./path/to/repo --format csv --output heatmap.csv
```

## Output Formats & Graph Model

GitLux represents any polyglot repository as a single typed graph:

- **Nodes:** `file`, `dir`, `symbol` (functions, types, classes), `commit`, `author`
- **Edges:** `defines`, `calls`, `imports`, `contains`, `modified_by`, `co_changed_with`

Export the graph to whatever fits your workflow:

| Format | Flag | Best For |
| :--- | :--- | :--- |
| **JSON** | `--format json` | Piping into scripts, `jq`, or web visualizers |
| **NDJSON** | `--format ndjson` | Streaming node and edge records |
| **Graphviz DOT** | `--format dot` | Quick architectural diagrams (`dot -Tsvg`) |
| **CSV** | `--format csv` | A combined table of node and edge records |
| **Binary** | `--format bin` | Native graph serialization (same format as `graph.bin`) |
| **DuckDB** | `--format duckdb` | Nodes and edges tables; optional native dependency |
| **Parquet** | `--format parquet` | Separate nodes and edges files; optional native dependency |

`export` writes to standard output unless `--output` is specified. `query` accepts
the same formats and exports matching nodes and edges between them. Binary data
should be redirected to a file. DuckDB and Parquet require `--output`: Parquet
uses the provided path as a prefix for `.nodes.parquet` and `.edges.parquet`.
Those formats refuse to overwrite existing files.

The heatmap contains symmetric counts of commits in which each pair of files
changed. For merge commits, changes are measured against the first parent.

## How It Works

1. **Git Walk:** Reads repository layout, commit history, and file diffs directly from `.git` without spawning a shell subprocess.
2. **Parse & Extract:** Scans tracked source files across languages using lightweight lexers / pluggable parsers to pull out symbols, definitions, and imports.
3. **Graph Build:** Deduplicates nodes, resolves cross-file edges, and writes the unified graph straight to memory or disk.

## Build & Install

### Requirements
- A C11-compatible compiler (`gcc` or `clang`)
- `make` or `cmake` (3.16+)
- zlib development headers and library
- Git and network access at configure time to fetch the pinned libgit2 source
- Optional: DuckDB development library for DuckDB/Parquet export

### Build from Source

```bash
git clone https://github.com/dotBet/GitLux.git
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

### Optional backends

To enable Tree-sitter for C, C++, Python, JavaScript, TypeScript, SQL, and C#:

```bash
cmake -S . -B build -DGITLUX_TREE_SITTER=ON
cmake --build build
gitlux build ./path/to/repo --parser tree-sitter
```

The default parser is `lexical`; extensions without a Tree-sitter grammar use the
lexical parser. Tree-sitter resolves calls by same-file symbol name first, then
by an unambiguous name in the graph; it is not type-aware. SQL table references
are linked when their definitions can be resolved by name. Ambiguous or
unresolved references may be omitted.

Enable DuckDB/Parquet using an installed DuckDB C library and header:

```bash
cmake -S . -B build -DGITLUX_DUCKDB=ON -DDUCKDB_INCLUDE_DIR=<include-dir> -DDUCKDB_LIBRARY=<library-file>
cmake --build build
gitlux export --repo ./path/to/repo --format duckdb --output graph.duckdb
gitlux export --repo ./path/to/repo --format parquet --output graph
```

## Limitations

- Submodule contents are not indexed automatically.
- History edges describe actual changed paths, not rename detection; merge commits
  are compared to their first parent.
- Binary graph serialization uses native integer representation and is not a
  cross-platform interchange format.
- Lexical parsing and name-based Tree-sitter call resolution are not type-aware.

## Roadmap
- Improve symbol and import resolution across languages.
- Add portable, versioned binary interchange.

## Non-Goals
Not a full LSP: GitLux trades live IDE-grade type checking for speed, simplicity, and zero-config polyglot coverage.
No background daemon: It runs as a single CLI invocation, writes the graph, and exits.