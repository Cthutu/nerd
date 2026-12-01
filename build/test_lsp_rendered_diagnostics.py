"""Compare LSP's rich diagnostic payload with the actual compiler renderer."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from test_lsp_unicode_sync import frame, read_frames

ROOT = Path(__file__).resolve().parents[1]

def compare(compiler, path):
    env = dict(os.environ, COLUMNS="80")
    cli = subprocess.run([str(compiler), "check", path.as_posix()],
                         capture_output=True, env=env, timeout=30)
    assert cli.returncode != 0, "Fixture must fail compilation"
    build = subprocess.run([str(compiler), "build", path.as_posix()],
                           capture_output=True, env=env, timeout=30)
    assert build.returncode != 0 and build.stderr == cli.stderr, (build.stderr, cli.stderr)
    messages = [
        {"jsonrpc":"2.0", "id":1, "method":"initialize", "params":{"rootUri":path.parent.as_uri(), "capabilities":{}}},
        {"jsonrpc":"2.0", "method":"initialized", "params":{}},
        {"jsonrpc":"2.0", "method":"textDocument/didOpen", "params":{"textDocument":{"uri":path.as_uri(), "languageId":"nerd", "version":1, "text":path.read_text(encoding="utf-8")}}},
        {"jsonrpc":"2.0", "id":2, "method":"shutdown", "params":None},
        {"jsonrpc":"2.0", "method":"exit", "params":None},
    ]
    result = subprocess.run([str(compiler), "lsp"], input=b"".join(frame(m) for m in messages), capture_output=True, env=env, timeout=30, check=True)
    diagnostics = [d for m in read_frames(result.stdout) if m.get("method") == "textDocument/publishDiagnostics" for d in m["params"]["diagnostics"]]
    assert diagnostics, result.stderr.decode(errors="replace")
    rendered = diagnostics[0]["data"]["nerdRendered"]
    expected = cli.stderr.decode("utf-8").replace("\r\n", "\n")
    assert rendered.replace(path.as_uri(), path.as_posix()).replace("\\", "/") == expected.replace("\\", "/"), (rendered, expected)
    assert b"\x1b[1;31merror:" not in result.stderr, result.stderr
    assert "\x1b[" in rendered and "|" in rendered
    assert diagnostics[0]["message"] in rendered
    print("PASS: CLI/LSP diagnostic equality:", path.name)

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--nerd", type=Path, required=True)
    parser.add_argument("--source", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="nerd-rich-diagnostic-") as folder:
        path = Path(folder) / "main.n"
        path.write_text("-- café\nmain :: fn () {\n    for i in [0 .. 4] {\n    }\n}\n", encoding="utf-8")
        compare(args.nerd.resolve(), path)
        path.write_text("main :: fn () {\n    missing()\n}\n", encoding="utf-8")
        compare(args.nerd.resolve(), path)
    if args.source:
        compare(args.nerd.resolve(), args.source.resolve())
