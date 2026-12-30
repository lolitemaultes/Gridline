#!/usr/bin/env python3
"""Drive Gridline's MCP server from the command line (OpenCode integration).

Two transports:

  * headless  -- spawn `gridline mcp <project>` and talk JSON-RPC over stdio
                 (works on any project file, no app or permissions needed)
  * attach    -- spawn `gridline mcp --attach`, which forwards to the running
                 Gridline app (needs "Allow AI assistants to control Gridline"
                 and the token in Settings > Integrations)

Examples:

  gridline_mcp.py -p song.gridline tools
  gridline_mcp.py -p song.gridline call get_song
  gridline_mcp.py -p song.gridline call set_song '{"tempo": 128}'
  gridline_mcp.py -p song.gridline lua tools/some_script.lua
  echo '{"tool":"get_song"}
        {"tool":"add_pattern","arguments":{"name":"Verse"}}' \
      | gridline_mcp.py -p song.gridline run
  gridline_mcp.py -p song.gridline run --file calls.jsonl --pretty
  gridline_mcp.py --attach tools

The MCP protocol itself is newline-delimited JSON-RPC on stdin/stdout; this
script does the initialize handshake, then one call at a time, keeping one
server process for the whole run (so edits stay in memory until save_project).
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

PROTOCOL_VERSION = "2025-06-18"
CLIENT_INFO = {"name": "opencode-gridline", "version": "1.0"}


def find_gridline(explicit):
    if explicit:
        return explicit
    env = os.environ.get("GRIDLINE_BIN")
    if env:
        return env
    here = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    for candidate in (os.path.join(here, "build", "gridline"), shutil.which("gridline")):
        if candidate and os.path.exists(candidate):
            return candidate
    return "gridline"


class McpClient:
    def __init__(self, gridline, args, verbose=False):
        self.errlog = tempfile.TemporaryFile(mode="w+b")
        self.proc = subprocess.Popen(
            [gridline, "mcp"] + args,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=self.errlog,
            bufsize=0,
            text=True,
        )
        self.next_id = 1
        self.verbose = verbose
        self.pending = []
        self._request("initialize", {
            "protocolVersion": PROTOCOL_VERSION,
            "capabilities": {},
            "clientInfo": CLIENT_INFO,
        })
        self._notify("notifications/initialized")

    def _send(self, msg):
        data = json.dumps(msg, separators=(",", ":"))
        if self.verbose:
            print("--> " + data[:400], file=sys.stderr)
        self.proc.stdin.write(data + "\n")
        self.proc.stdin.flush()

    def _notify(self, method, params=None):
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        self._send(msg)

    def _read_message(self):
        while True:
            line = self.proc.stdout.readline()
            if not line:
                err = self.stderr_text()
                raise RuntimeError("MCP server exited" + (":\n" + err if err else ""))
            line = line.strip()
            if not line:
                continue
            try:
                return json.loads(line)
            except json.JSONDecodeError:
                continue

    def _request(self, method, params=None):
        rid = self.next_id
        self.next_id += 1
        msg = {"jsonrpc": "2.0", "id": rid, "method": method}
        if params is not None:
            msg["params"] = params
        self._send(msg)
        while True:
            reply = self._read_message()
            if reply.get("id") == rid and ("result" in reply or "error" in reply):
                if "error" in reply:
                    raise RuntimeError("JSON-RPC error: " + json.dumps(reply["error"]))
                return reply["result"]
            if "method" in reply:
                self.pending.append(reply)  # notifications (progress, ...)
                continue

    def list_tools(self):
        tools = []
        cursor = None
        while True:
            params = {"cursor": cursor} if cursor else {}
            result = self._request("tools/list", params)
            tools.extend(result.get("tools", []))
            cursor = result.get("nextCursor")
            if not cursor:
                return tools

    def call(self, tool, arguments=None):
        return self._request("tools/call", {"name": tool, "arguments": arguments or {}})

    def close(self):
        try:
            self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.terminate()
        if self.verbose:
            err = self.stderr_text()
            if err:
                print("--- server stderr ---\n" + err, file=sys.stderr)
        self.errlog.close()

    def stderr_text(self):
        try:
            self.errlog.seek(0)
            return self.errlog.read().decode("utf-8", "replace")
        except Exception:
            return ""


def unwrap(result):
    """The useful payload of a tools/call result."""
    if "structuredContent" in result:
        return result["structuredContent"]
    content = result.get("content") or []
    texts = [c.get("text", "") for c in content if c.get("type") == "text"]
    text = "\n".join(t for t in texts if t)
    try:
        return json.loads(text)
    except (json.JSONDecodeError, TypeError):
        return text


def is_error(result):
    return bool(result.get("isError"))


def emit(obj, pretty):
    if pretty:
        print(json.dumps(obj, indent=2, ensure_ascii=False))
    else:
        print(json.dumps(obj, ensure_ascii=False, separators=(",", ":")))


def parse_call(entry):
    """One line of a run plan.

    {"tool": .., "arguments": ..}   any MCP tool (also {"name": ..})
    ["tool", {..}]                  the same, short
    {"lua": "file.lua"}            run_script with the file's source (or inline code)
    {"render": {..}}               render_audio with these arguments
    {"save": true}                 save_project
    """
    if isinstance(entry, list):
        return entry[0], (entry[1] if len(entry) > 1 else {})
    if "tool" in entry:
        return entry["tool"], entry.get("arguments") or {}
    if "name" in entry:
        return entry["name"], entry.get("arguments") or {}
    if "lua" in entry:
        source = entry["lua"]
        if isinstance(source, str) and os.path.isfile(source):
            with open(source, encoding="utf-8") as f:
                source = f.read()
        args = {"code": source}
        if "name" in entry:
            args["name"] = entry["name"]
        if "seed" in entry:
            args["seed"] = entry["seed"]
        return "run_script", args
    if "render" in entry:
        return "render_audio", entry["render"] or {}
    if "save" in entry:
        return "save_project", entry.get("save") if isinstance(entry.get("save"), dict) else {}
    raise ValueError("a call needs a tool name: " + json.dumps(entry)[:200])


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-p", "--project", help="project file (.gridline or .flp) for the headless server")
    ap.add_argument("--export-dir", help="folder renders and exports may write to")
    ap.add_argument("--read-only", action="store_true", help="refuse every editing tool")
    ap.add_argument("--attach", action="store_true", help="talk to the running Gridline app instead")
    ap.add_argument("--endpoint", help="mcp-endpoint.json of the app (with --attach)")
    ap.add_argument("--gridline", help="path to the gridline executable (default: build/gridline or PATH)")
    ap.add_argument("--pretty", action="store_true", help="indent JSON output")
    ap.add_argument("--raw", action="store_true", help="print the whole tools/call result")
    ap.add_argument("--verbose", "-v", action="store_true", help="log traffic and the server's stderr")
    ap.add_argument("--output", "-o", help="write results to this file instead of stdout")
    ap.add_argument("--backup", action="store_true", help="copy the project aside before the session")
    # The same flags on every subcommand, so they work before or after it.
    # SUPPRESS keeps a subparser's default from overwriting a value given earlier.
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--pretty", action="store_true", default=argparse.SUPPRESS)
    common.add_argument("--raw", action="store_true", default=argparse.SUPPRESS)
    common.add_argument("--verbose", "-v", action="store_true", default=argparse.SUPPRESS)
    common.add_argument("--output", "-o", default=argparse.SUPPRESS)
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("tools", parents=[common], help="list tool names and descriptions")
    c = sub.add_parser("call", parents=[common], help="call one tool")
    c.add_argument("tool")
    c.add_argument("arguments", nargs="?", default="{}", help="JSON object of arguments")
    l = sub.add_parser("lua", parents=[common], help="run a Lua project script through run_script")
    l.add_argument("script_file")
    r = sub.add_parser("run", parents=[common], help="run calls from JSONL on stdin or --file")
    r.add_argument("--file", help="read the calls from this file")
    r.add_argument("--batch", action="store_true", help="send them as one MCP `batch` (one undo step)")
    args = ap.parse_args(argv)

    if args.attach:
        server_args = ["--attach"] + (["--endpoint", args.endpoint] if args.endpoint else [])
    else:
        if not args.project:
            ap.error("--project is required unless --attach is used")
        server_args = [args.project]
        if args.export_dir:
            server_args += ["--export-dir", args.export_dir]
        if args.read_only:
            server_args.append("--read-only")

    if args.backup and not args.attach and args.project and os.path.exists(args.project):
        stamp = time.strftime("%Y%m%d-%H%M%S")
        shutil.copy2(args.project, args.project + ".bak-" + stamp)

    out = open(args.output, "w", encoding="utf-8") if args.output else sys.stdout
    client = McpClient(find_gridline(args.gridline), server_args, verbose=args.verbose)
    failed = False
    try:
        if args.command == "tools":
            for t in client.list_tools():
                desc = (t.get("description") or "").strip().split("\n")[0]
                emit({"name": t.get("name"), "description": desc}, args.pretty or bool(out is not sys.stdout))
        elif args.command == "call":
            arguments = json.loads(args.arguments) if args.arguments else {}
            try:
                result = client.call(args.tool, arguments)
            except RuntimeError as exc:
                emit({"tool": args.tool, "error": str(exc)}, args.pretty)
                return 1
            failed = is_error(result)
            emit(result if args.raw else unwrap(result), args.pretty or bool(out is not sys.stdout))
        elif args.command == "lua":
            with open(args.script_file, encoding="utf-8") as f:
                script = f.read()
            result = client.call("run_script", {"code": script, "name": os.path.basename(args.script_file)})
            failed = is_error(result)
            emit(result if args.raw else unwrap(result), args.pretty or bool(out is not sys.stdout))
        elif args.command == "run":
            stream = open(args.file, encoding="utf-8") if args.file else sys.stdin
            calls = []
            for line in stream:
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                calls.append(parse_call(json.loads(line)))
            if args.file:
                stream.close()
            if args.batch:
                result = client.call("batch", {"calls": [{"tool": t, "arguments": a} for t, a in calls]})
                failed = is_error(result)
                emit(result if args.raw else unwrap(result), args.pretty or bool(out is not sys.stdout))
            else:
                for tool, arguments in calls:
                    try:
                        result = client.call(tool, arguments)
                    except RuntimeError as exc:
                        failed = True
                        emit({"tool": tool, "error": str(exc)}, args.pretty)
                        break
                    failed = failed or is_error(result)
                    emit({"tool": tool, "result": result if args.raw else unwrap(result),
                          **({"isError": True} if is_error(result) else {})},
                         args.pretty or bool(out is not sys.stdout))
    finally:
        client.close()
        if out is not sys.stdout:
            out.close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
