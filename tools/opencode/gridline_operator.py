#!/usr/bin/env python3
"""Safe operator wrapper for controlling Gridline via MCP/CLI.

This is a thin control surface over the existing integration (gridline_mcp.py,
Gridline MCP server, CLI). It does not replace MCP; it standardizes safe usage.

Examples:
  gridline_operator.py doctor
  gridline_operator.py doctor --attach
  gridline_operator.py capabilities --attach
  gridline_operator.py snapshot -p song.gridline --export-dir out
  gridline_operator.py snapshot --attach
  gridline_operator.py call -p song.gridline get_song
  gridline_operator.py call --attach transport '{"action":"status"}'
  gridline_operator.py plan --file ops.jsonl -p song.gridline --export-dir out --backup
  gridline_operator.py cli -- render song.gridline -o out.wav
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from typing import Any

from gridline_mcp import McpClient, find_gridline, is_error, unwrap


def emit(obj: Any, pretty: bool = False) -> None:
    if pretty:
        print(json.dumps(obj, indent=2, ensure_ascii=False))
    else:
        print(json.dumps(obj, ensure_ascii=False, separators=(",", ":")))


def load_json_arg(s: str | None) -> dict:
    if not s:
        return {}
    v = json.loads(s)
    if not isinstance(v, dict):
        raise SystemExit("arguments must be a JSON object")
    return v


def endpoint_path(explicit: str | None) -> str:
    if explicit:
        return explicit
    return os.path.expanduser("~/.config/gridline/mcp-endpoint.json")


def read_endpoint(explicit: str | None) -> dict:
    p = endpoint_path(explicit)
    try:
        with open(p, encoding="utf-8") as f:
            d = json.load(f)
        # Never expose token.
        if "token" in d:
            d["tokenPresent"] = bool(d.get("token"))
            d.pop("token", None)
        d["_path"] = p
        return d
    except Exception as e:
        return {"_path": p, "error": str(e)}


def make_client(args: argparse.Namespace) -> McpClient:
    gridline = find_gridline(getattr(args, "gridline", None))
    if args.attach:
        server_args = ["--attach"] + (["--endpoint", args.endpoint] if args.endpoint else [])
    else:
        if not args.project:
            raise SystemExit("--project is required unless --attach is used")
        server_args = [args.project]
        if args.export_dir:
            server_args += ["--export-dir", args.export_dir]
        if getattr(args, "read_only", False):
            server_args.append("--read-only")
    if getattr(args, "backup", False) and not args.attach and args.project and os.path.exists(args.project):
        stamp = time.strftime("%Y%m%d-%H%M%S")
        bak = args.project + ".bak-" + stamp
        shutil.copy2(args.project, bak)
        print(json.dumps({"backup": bak}), file=sys.stderr)
    return McpClient(gridline, server_args, verbose=getattr(args, "verbose", False))


def cmd_doctor(args: argparse.Namespace) -> int:
    gridline = find_gridline(args.gridline)
    info: dict[str, Any] = {
        "gridline": gridline,
        "gridline_exists": os.path.exists(gridline),
        "cwd": os.getcwd(),
    }
    try:
        p = subprocess.run([gridline, "--version"], capture_output=True, text=True, timeout=10)
        info["version"] = (p.stdout or p.stderr).strip()
        info["version_exit"] = p.returncode
    except Exception as e:
        info["version_error"] = str(e)
    info["endpoint"] = read_endpoint(args.endpoint)
    ep = info["endpoint"]
    if "pid" in ep:
        pid = ep.get("pid")
        try:
            os.kill(int(pid), 0)
            info["endpoint_pid_alive"] = True
        except Exception:
            info["endpoint_pid_alive"] = False
    # Optional live probe
    if args.attach:
        try:
            c = McpClient(gridline, ["--attach"] + (["--endpoint", args.endpoint] if args.endpoint else []), verbose=False)
            try:
                song = unwrap(c.call("get_song", {}))
                info["attach"] = {
                    "ok": True,
                    "appConnected": song.get("appConnected"),
                    "editsAllowed": song.get("editsAllowed"),
                    "title": song.get("title"),
                    "modified": song.get("modified"),
                    "projectFile": song.get("projectFile"),
                    "counts": song.get("counts"),
                }
            finally:
                c.close()
        except Exception as e:
            info["attach"] = {"ok": False, "error": str(e)}
    emit(info, args.pretty)
    return 0


def cmd_snapshot(args: argparse.Namespace) -> int:
    c = make_client(args)
    try:
        snap: dict[str, Any] = {"mode": "attach" if args.attach else "headless"}
        if not args.attach:
            snap["project"] = os.path.abspath(args.project)
            if args.export_dir:
                snap["exportDir"] = os.path.abspath(args.export_dir)
        # Core state
        for name, payload in [
            ("song", ("get_song", {})),
            ("history", ("get_history", {})),
            ("channels", ("list_channels", {})),
            ("patterns", ("list_patterns", {})),
            ("playlist", ("get_playlist", {})),
            ("mixer", ("get_mixer", {"all": True})),
            ("markers", ("get_markers", {})),
            ("automation", ("get_automation", {})),
        ]:
            try:
                r = c.call(payload[0], payload[1])
                snap[name] = unwrap(r)
            except Exception as e:
                snap[name] = {"error": str(e)}
        # App-only state
        if args.attach or True:
            for name, payload in [
                ("transport", ("transport", {})),
                ("layout", ("layout", {})),
                ("windows", ("windows", {})),
            ]:
                try:
                    r = c.call(payload[0], payload[1])
                    snap[name] = unwrap(r)
                except Exception as e:
                    snap[name] = {"error": str(e)}
        emit(snap, args.pretty)
        return 0
    finally:
        c.close()


def cmd_capabilities(args: argparse.Namespace) -> int:
    c = make_client(args)
    try:
        caps: dict[str, Any] = {"mode": "attach" if args.attach else "headless"}
        tools = c.list_tools()
        caps["toolCount"] = len(tools)
        caps["tools"] = [{"name": t.get("name"), "description": (t.get("description") or "").split("\n")[0]} for t in tools]
        # Probe key app-only calls safely
        probes = [
            ("get_song", {}),
            ("transport", {}),
            ("layout", {}),
            ("windows", {}),
            ("get_settings", {"prefix": "mcp.", "limit": 20}),
            ("list_commands", {"query": "save", "limit": 5}),
            ("browse", {"query": "kick type:audio", "limit": 1}),
        ]
        results = {}
        for name, payload in probes:
            try:
                r = c.call(name, payload)
                v = unwrap(r)
                if is_error(r):
                    results[name] = {"ok": False, "error": v}
                else:
                    # Keep small summaries
                    if isinstance(v, dict):
                        results[name] = {"ok": True, "keys": list(v.keys())[:20]}
                        if name == "get_song":
                            results[name]["appConnected"] = v.get("appConnected")
                            results[name]["editsAllowed"] = v.get("editsAllowed")
                        if name == "list_commands":
                            results[name]["total"] = v.get("total")
                            results[name]["note"] = v.get("note")
                        if name == "windows":
                            results[name]["count"] = len(v.get("windows", []))
                        if name == "browse":
                            results[name]["count"] = len(v.get("files", []))
                        if name == "get_settings":
                            results[name]["count"] = len(v.get("settings", []))
                    else:
                        results[name] = {"ok": True, "type": type(v).__name__}
            except Exception as e:
                results[name] = {"ok": False, "error": str(e)}
        caps["probes"] = results
        emit(caps, args.pretty)
        return 0
    finally:
        c.close()


def cmd_call(args: argparse.Namespace) -> int:
    c = make_client(args)
    try:
        arguments = load_json_arg(args.arguments)
        try:
            result = c.call(args.tool, arguments)
        except RuntimeError as e:
            emit({"tool": args.tool, "error": str(e)}, args.pretty)
            return 1
        failed = is_error(result)
        emit(result if args.raw else unwrap(result), args.pretty)
        return 1 if failed else 0
    finally:
        c.close()


def parse_plan_line(line: str):
    line = line.strip()
    if not line or line.startswith("#"):
        return None
    entry = json.loads(line)
    if isinstance(entry, list):
        return entry[0], (entry[1] if len(entry) > 1 else {})
    if "tool" in entry:
        return entry["tool"], entry.get("arguments") or {}
    if "name" in entry:
        return entry["name"], entry.get("arguments") or {}
    if "lua" in entry:
        src = entry["lua"]
        if isinstance(src, str) and os.path.isfile(src):
            src = open(src, encoding="utf-8").read()
        return "run_script", {"code": src, "name": entry.get("name", "script.lua")}
    raise ValueError("invalid plan line: " + line[:200])


def cmd_plan(args: argparse.Namespace) -> int:
    # Safety: refuse plan execution that includes save unless explicitly allowed.
    lines = []
    stream = open(args.file, encoding="utf-8") if args.file else sys.stdin
    for line in stream:
        if line.strip() and not line.strip().startswith("#"):
            lines.append(line)
    if args.file:
        stream.close()
    calls = [parse_plan_line(l) for l in lines]
    calls = [c for c in calls if c]
    has_save = any(t == "save_project" for t, _ in calls)
    if has_save and not args.allow_save:
        emit({"error": "plan contains save_project; pass --allow-save to permit saving", "calls": len(calls)}, args.pretty)
        return 2
    if args.dry_run:
        emit({"dryRun": True, "calls": [{"tool": t, "arguments": a} for t, a in calls], "allowSave": args.allow_save}, args.pretty)
        return 0
    c = make_client(args)
    failed = False
    try:
        for tool, arguments in calls:
            try:
                result = c.call(tool, arguments)
            except RuntimeError as e:
                emit({"tool": tool, "error": str(e)}, args.pretty)
                return 1
            failed = failed or is_error(result)
            emit({"tool": tool, "result": unwrap(result), **({"isError": True} if is_error(result) else {})}, args.pretty)
            if is_error(result) and not args.continue_on_error:
                return 1
        return 1 if failed else 0
    finally:
        c.close()


def cmd_cli(args: argparse.Namespace) -> int:
    gridline = find_gridline(args.gridline)
    cmd = [gridline] + args.argv
    p = subprocess.run(cmd)
    return p.returncode


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--gridline", help="path to gridline executable")
    sub = ap.add_subparsers(dest="command", required=True)

    p = sub.add_parser("doctor", help="check gridline binary/endpoint/attach")
    p.add_argument("--attach", action="store_true")
    p.add_argument("--endpoint")
    p.add_argument("--pretty", action="store_true")
    p.set_defaults(func=cmd_doctor)

    p = sub.add_parser("snapshot", help="read current project/app state")
    p.add_argument("-p", "--project")
    p.add_argument("--export-dir")
    p.add_argument("--attach", action="store_true")
    p.add_argument("--endpoint")
    p.add_argument("--read-only", action="store_true")
    p.add_argument("--backup", action="store_true")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--pretty", action="store_true")
    p.set_defaults(func=cmd_snapshot)

    p = sub.add_parser("capabilities", help="list tools and probe real capabilities")
    p.add_argument("-p", "--project")
    p.add_argument("--export-dir")
    p.add_argument("--attach", action="store_true")
    p.add_argument("--endpoint")
    p.add_argument("--read-only", action="store_true")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--pretty", action="store_true")
    p.set_defaults(func=cmd_capabilities)

    p = sub.add_parser("call", help="call one MCP tool")
    p.add_argument("-p", "--project")
    p.add_argument("--export-dir")
    p.add_argument("--attach", action="store_true")
    p.add_argument("--endpoint")
    p.add_argument("--read-only", action="store_true")
    p.add_argument("--backup", action="store_true")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--pretty", action="store_true")
    p.add_argument("--raw", action="store_true")
    p.add_argument("tool")
    p.add_argument("arguments", nargs="?", default="{}")
    p.set_defaults(func=cmd_call)

    p = sub.add_parser("plan", help="run JSONL tool plan (safe by default)")
    p.add_argument("-p", "--project")
    p.add_argument("--export-dir")
    p.add_argument("--attach", action="store_true")
    p.add_argument("--endpoint")
    p.add_argument("--read-only", action="store_true")
    p.add_argument("--backup", action="store_true")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--pretty", action="store_true")
    p.add_argument("--file")
    p.add_argument("--dry-run", action="store_true")
    p.add_argument("--allow-save", action="store_true", help="allow save_project calls in the plan")
    p.add_argument("--continue-on-error", action="store_true")
    p.set_defaults(func=cmd_plan)

    p = sub.add_parser("cli", help="run gridline CLI command")
    p.add_argument("argv", nargs=argparse.REMAINDER, help="arguments after -- passed to gridline")
    p.set_defaults(func=cmd_cli)
    return ap


def main(argv: list[str]) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)
    # argparse.REMAINDER keeps leading '--'
    if args.command == "cli" and args.argv[:1] == ["--"]:
        args.argv = args.argv[1:]
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
