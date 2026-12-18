import json
import pathlib
import subprocess
import sys
import tempfile


binary, git = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="gitlux-ts-") as directory:
    root = pathlib.Path(directory)

    def run(*args):
        return subprocess.run(args, cwd=root, check=True, capture_output=True)

    run(git, "init", "-q")
    run(git, "config", "user.name", "Test")
    run(git, "config", "user.email", "test@example.invalid")
    sources = {
        "c.c": "int chelper(void) { return 1; }\nint cfunc(void) { return chelper(); }\n",
        "cpp.cpp": "class CppWidget {};\nint cpphelper() { return 1; }\nint cppfunc() { return cpphelper(); }\n",
        "python.py": "def pyhelper():\n    pass\ndef shared():\n    pass\ndef pyfunc():\n    pyhelper()\n    shared()\n",
        "duplicate.py": "def shared():\n    pass\n",
        "javascript.js": "import { value } from './other.js';\nfunction jsfunc() { pyhelper(); shared(); }\n",
        "typescript.ts": "function tshelper(): number { return 1; }\nfunction tsfunc(): number { return tshelper(); }\n",
        "component.tsx": "export function Component() { return <div>Hello</div>; }\n",
        "csharp.cs": "class CsWidget { public void CsHelper() {} public void CsMethod() { CsHelper(); } }\n",
        "schema.sql": "CREATE TABLE sql_table (id INTEGER);\nCREATE VIEW sql_view AS SELECT id FROM sql_table;\n",
    }
    for path, content in sources.items():
        (root / path).write_text(content, encoding="utf-8")
    run(git, "add", ".")
    run(git, "commit", "-qm", "fixture")
    run(binary, "build", str(root), "--parser", "tree-sitter")
    graph = json.loads(run(binary, "export", "--repo", str(root)).stdout)
    names = {node["name"] for node in graph["nodes"] if node["type"] == "symbol"}
    assert {"cfunc", "cppfunc", "pyfunc", "pyhelper", "jsfunc", "tsfunc",
            "CsWidget", "CsMethod", "CppWidget", "sql_table", "sql_view", "Component"} <= names, names
    by_id = {node["id"]: node for node in graph["nodes"]}
    calls = {(by_id[edge["source"]]["name"], by_id[edge["target"]]["name"])
             for edge in graph["edges"] if edge["type"] == "calls"}
    assert ("pyfunc", "pyhelper") in calls
    assert ("jsfunc", "pyhelper") in calls
    assert ("jsfunc", "shared") not in calls
    shared = [node for node in graph["nodes"] if node["type"] == "symbol" and node["name"] == "shared"]
    assert len(shared) == 2
    assert any(edge["type"] == "calls" and by_id[edge["source"]]["name"] == "pyfunc" and
               by_id[edge["target"]]["path"] == "python.py" and
               by_id[edge["target"]]["name"] == "shared" for edge in graph["edges"])
    assert {("cfunc", "chelper"), ("cppfunc", "cpphelper"),
            ("tsfunc", "tshelper"), ("CsMethod", "CsHelper")} <= calls, calls
    assert any(edge["type"] == "imports" and
               by_id[edge["target"]]["name"] == "./other.js"
               for edge in graph["edges"])
    assert any(edge["type"] == "imports" and by_id[edge["source"]]["name"] == "schema.sql" and
               by_id[edge["target"]]["name"] == "sql_table" for edge in graph["edges"])
    (root / "tests").mkdir()
    (root / "tests" / "excluded.py").write_text("def excluded_symbol():\n    pass\n", encoding="utf-8")
    run(git, "add", "tests")
    run(git, "commit", "-qm", "add tests")
    run(binary, "build", str(root), "--parser", "tree-sitter", "--exclude", "tests")
    graph = json.loads(run(binary, "export", "--repo", str(root)).stdout)
    assert not any(node["name"] == "excluded_symbol" or node["path"] == "tests/excluded.py"
                   for node in graph["nodes"])
