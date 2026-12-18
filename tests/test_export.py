import csv
import io
import json
import pathlib
import struct
import subprocess
import sys
import tempfile


binary, git, *duckdb_check = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="gitlux-export-") as directory:
    root = pathlib.Path(directory)

    def run(*args):
        return subprocess.run(args, cwd=root, check=True, capture_output=True)

    run(git, "init", "-q")
    run(git, "config", "user.name", "Test")
    run(git, "config", "user.email", "test@example.invalid")
    main_branch = run(git, "symbolic-ref", "--short", "HEAD").stdout.decode().strip()
    (root / "sample.py").write_text("def hello():\n    pass\n", encoding="utf-8")
    (root / "other.py").write_text("def other():\n    pass\n", encoding="utf-8")
    run(git, "add", ".")
    run(git, "commit", "-qm", "initial")
    (root / "sample.py").write_text("def hello():\n    return 1\n", encoding="utf-8")
    run(git, "add", ".")
    run(git, "commit", "-qm", "change one file")
    run(git, "gc", "--prune=now")
    run(binary, "build", str(root))

    def export(format):
        return run(binary, "export", "--repo", str(root), "--format", format).stdout

    graph = json.loads(export("json"))
    assert any(node["name"] == "hello" for node in graph["nodes"])
    assert any(edge["type"] == "defines" for edge in graph["edges"])
    lines = [json.loads(line) for line in export("ndjson").splitlines()]
    assert len(lines) == len(graph["nodes"]) + len(graph["edges"])
    rows = list(csv.DictReader(io.StringIO(export("csv").decode("utf-8"))))
    assert len(rows) == len(lines)
    assert all(None not in row for row in rows)
    assert any(row["record"] == "edge" and row["type"] == "defines" for row in rows)
    dot = export("dot").decode("utf-8")
    assert dot.startswith("digraph gitlux {") and '"defines"' in dot
    version, count = struct.unpack("=II", export("bin")[:8])
    assert version == 1 and count == len(graph["nodes"])
    destination = root / "export.json"
    run(binary, "export", "--repo", str(root), "--output", str(destination))
    assert json.loads(destination.read_text(encoding="utf-8")) == graph
    query = json.loads(run(binary, "query", "--repo", str(root), "--node",
                           "hello", "--format", "json").stdout)
    assert any(node["name"] == "hello" for node in query["nodes"])
    heatmap = json.loads(run(binary, "heatmap", "--repo", str(root),
                             "--format", "json").stdout)
    sample = heatmap["files"].index("sample.py")
    other = heatmap["files"].index("other.py")
    assert heatmap["matrix"][sample][other] == 1
    assert heatmap["matrix"][other][sample] == 1
    assert heatmap["matrix"][sample][sample] == 0
    matrix_csv = list(csv.reader(io.StringIO(run(binary, "heatmap", "--repo",
                                                str(root)).stdout.decode())))
    assert len(matrix_csv) == len(heatmap["files"]) + 1
    assert all(len(row) == len(heatmap["files"]) + 1 for row in matrix_csv)
    if duckdb_check:
        db = root / "graph.duckdb"
        parquet = root / "graph's"
        run(binary, "export", "--repo", str(root), "--format", "duckdb", "--output", str(db))
        run(binary, "export", "--repo", str(root), "--format", "parquet", "--output", str(parquet))
        run(duckdb_check[0], str(db), str(parquet) + ".nodes.parquet",
            str(parquet) + ".edges.parquet", str(len(graph["nodes"])), str(len(graph["edges"])))
        duplicate = subprocess.run([binary, "export", "--repo", str(root), "--format", "duckdb",
                                    "--output", str(db)], cwd=root, capture_output=True)
        assert duplicate.returncode != 0 and b"already exists" in duplicate.stderr

    (root / "sample.py").write_text("def changed():\n    pass\n", encoding="utf-8")
    output = run(binary, "build", str(root)).stdout.decode()
    assert "Reusing cached history" in output and "[git] commit" not in output
    assert b"changed" in run(binary, "query", "--repo", str(root),
                              "--node", "changed").stdout
    run(git, "add", "sample.py")
    run(git, "commit", "-qm", "third")
    output = run(binary, "build", str(root)).stdout.decode()
    assert "Reusing cached history" in output and output.count("[git] commit") == 1
    incremental = json.loads(export("json"))
    (root / ".gitlux" / "history").unlink()
    run(binary, "build", str(root))
    full = json.loads(export("json"))
    for kind in ("nodes", "edges"):
        normalize = lambda values: sorted(json.dumps(v, sort_keys=True) for v in values)
        assert normalize(incremental[kind]) == normalize(full[kind])
    first_commit = run(git, "rev-list", "--max-parents=0", "HEAD").stdout.decode().strip()
    run(git, "switch", "-qc", "alternate", first_commit)
    (root / "other.py").write_text("def alternate():\n    pass\n", encoding="utf-8")
    run(git, "add", "other.py")
    run(git, "commit", "-qm", "alternate history")
    output = run(binary, "build", str(root)).stdout.decode()
    assert "Reusing cached history" not in output
    assert output.count("[git] commit") == 2
    run(git, "switch", "-q", main_branch)
    run(git, "merge", "--no-ff", "alternate", "-qm", "merge")
    merge_id = run(git, "rev-parse", "HEAD").stdout.decode().strip()
    run(binary, "build", str(root))
    merged = json.loads(export("json"))
    nodes = {node["id"]: node for node in merged["nodes"]}
    changed_at_merge = {nodes[edge["source"]]["name"] for edge in merged["edges"]
                        if edge["type"] == "modified_by" and
                        nodes[edge["target"]]["name"] == merge_id}
    assert changed_at_merge == {"other.py"}, changed_at_merge
    (root / ".gitlux" / "history").unlink()
    run(binary, "build", str(root))
    rebuilt = json.loads(export("json"))
    for kind in ("nodes", "edges"):
        assert normalize(merged[kind]) == normalize(rebuilt[kind])

    for folder in ("tests", "tests/nested", "tests-more", "src/generated", "other/tests"):
        (root / folder).mkdir(parents=True, exist_ok=True)
    for path in ("tests/skip.py", "tests/nested/deep.py", "tests-more/keep.py",
                 "src/generated/skip.py", "other/tests/keep.py"):
        (root / path).write_text("def symbol_" + path.replace("/", "_").replace("-", "_").replace(".", "_") +
                                 "():\n    pass\n", encoding="utf-8")
    (root / "sample.py").write_text("def co_changed():\n    pass\n", encoding="utf-8")
    run(git, "add", "tests", "tests-more", "src/generated", "other/tests", "sample.py")
    run(git, "commit", "-qm", "add excluded and included files")
    run(git, "rm", "-q", "tests/nested/deep.py")
    run(git, "commit", "-qm", "delete excluded file")
    run(binary, "build", str(root))
    excluded = run(binary, "build", str(root), "--exclude", r".\tests\\",
                   "--exclude", "src/generated/").stdout.decode()
    assert "Reusing cached history" not in excluded
    assert "Excluding directory: tests" in excluded
    assert "Excluding directory: src/generated" in excluded
    graph = json.loads(export("json"))
    paths = {node["path"] for node in graph["nodes"] if node["type"] in ("file", "dir", "symbol")}
    assert not any(path == "tests" or path.startswith("tests/") or
                   path == "src/generated" or path.startswith("src/generated/") for path in paths), paths
    assert "tests-more/keep.py" in paths and "other/tests/keep.py" in paths
    heatmap = json.loads(run(binary, "heatmap", "--repo", str(root), "--format", "json").stdout)
    assert not any(path.startswith(("tests/", "src/generated/")) for path in heatmap["files"])
    nodes = {node["id"]: node for node in graph["nodes"]}
    assert all(not nodes[edge["source"]]["name"].startswith(("tests/", "src/generated/"))
               for edge in graph["edges"] if edge["type"] == "modified_by")
    commit_count = int(run(git, "rev-list", "--count", "HEAD").stdout)
    assert len([node for node in graph["nodes"] if node["type"] == "commit"]) == commit_count
    output = run(binary, "build", str(root)).stdout.decode()
    assert "Reusing cached history" not in output
    restored = json.loads(export("json"))
    assert any(node["path"] == "tests/nested/deep.py" for node in restored["nodes"])
    assert any(node["path"] == "src/generated/skip.py" for node in restored["nodes"])
    output = run(binary, "build", str(root)).stdout.decode()
    assert "Reusing cached history" in output
    for invalid in ("", ".", "../tests", "/tests", "src/../tests", "C:\\tests"):
        result = subprocess.run([binary, "build", str(root), "--exclude", invalid],
                                cwd=root, capture_output=True)
        assert result.returncode != 0 and b"invalid exclusion" in result.stderr, invalid
    result = subprocess.run([binary, "build", str(root), "--exclude"],
                            cwd=root, capture_output=True)
    assert result.returncode != 0
