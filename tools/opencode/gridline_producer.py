#!/usr/bin/env python3
"""Autonomous music-production workflows for Gridline (OpenCode integration).

This CLI sits on top of ``gridline_mcp.py`` and adds:

  analyze   read-only musical/production report (works on live app or headless)
  plan      deterministic plan from a style/brief (no project touched)
  produce   compose + arrange + mix + master + render + verify a new project
  mix       apply a mix/master profile to an existing project by role names

Examples:

  gridline_producer.py -p song.gridline analyze
  gridline_producer.py --attach analyze
  gridline_producer.py plan --style house --title "Neon Drive" --key "F minor" --template short
  gridline_producer.py -p new.gridline --export-dir out produce \\
      --style trance --title "Skyline" --key "E minor" --tempo 138 --template standard \\
      --target-lufs -11 --render skyline.wav --save --backup --report out/skyline.report.json
  gridline_producer.py -p song.gridline mix --profile lofi --target-lufs -14 \\
      --render remix.wav --save --backup

Safety:
  * ``produce`` refuses a non-empty project unless you pass ``--allow-existing``.
  * ``--backup`` copies the project aside before a headless session.
  * ``--dry-run`` on produce prints the plan without connecting.
  * live app edits require Gridline's MCP permission ("editsAllowed").
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

from producer_engine import (
    ProducerError, Session, analyze_project, apply_mix_profile, apply_production,
    format_analysis, format_production_report,
)
from producer_plan import TEMPLATES, build_plan, plan_summary, validate_plan
from producer_styles import STYLES


PLAN_TEMPLATES = list(TEMPLATES.keys())
STYLE_CHOICES = list(STYLES.keys())
MOOD_CHOICES = ["uplifting", "dark", "chill", "energetic"]


def add_plan_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--style", default="house", choices=STYLE_CHOICES, help="style profile (default house)")
    parser.add_argument("--title", default="Untitled", help="song title")
    parser.add_argument("--key", help="key, e.g. 'F minor' (default: style key)")
    parser.add_argument("--tempo", type=float, help="tempo in BPM (default: style tempo)")
    parser.add_argument("--mood", choices=MOOD_CHOICES, help="harmonic mood")
    parser.add_argument("--template", default="standard", choices=PLAN_TEMPLATES,
                        help="arrangement template (short/standard/extended)")
    parser.add_argument("--target-lufs", type=float, help="loudness target (default: style target)")
    parser.add_argument("--seed", type=int, default=1, help="deterministic seed")
    parser.add_argument("--author", default="", help="song author")
    parser.add_argument("--swing", type=float, help="global swing 0..1 (default: style swing)")
    parser.add_argument("--plan-out", help="write the generated plan JSON here")


def add_common_options(parser: argparse.ArgumentParser) -> None:
    """Global flags accepted both before and after the subcommand (SUPPRESS keeps earlier values)."""
    parser.add_argument("-p", "--project", default=argparse.SUPPRESS, help="project file (.gridline)")
    parser.add_argument("--export-dir", default=argparse.SUPPRESS, help="render/export folder (headless)")
    parser.add_argument("--attach", action="store_true", default=argparse.SUPPRESS, help="use the running app")
    parser.add_argument("--endpoint", default=argparse.SUPPRESS, help="mcp-endpoint.json for --attach")
    parser.add_argument("--gridline", default=argparse.SUPPRESS, help="path to gridline executable")
    parser.add_argument("--backup", action="store_true", default=argparse.SUPPRESS, help="backup before editing")
    parser.add_argument("--verbose", "-v", action="store_true", default=argparse.SUPPRESS, help="log progress")
    parser.add_argument("--json", action="store_true", default=argparse.SUPPRESS, help="print JSON")
    parser.add_argument("--report", default=argparse.SUPPRESS, help="write JSON report here")


def build_arg_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    add_common_options(ap)
    sub = ap.add_subparsers(dest="command", required=True)

    a = sub.add_parser("analyze", help="read-only project analysis and production suggestions")
    add_common_options(a)
    a.add_argument("--no-measure", action="store_true", help="skip the in-memory loudness render")

    p = sub.add_parser("plan", help="generate an inspectable production plan (no project edits)")
    add_common_options(p)
    add_plan_options(p)

    b = sub.add_parser("produce", help="build a complete production on a new/empty project")
    add_common_options(b)
    add_plan_options(b)
    b.add_argument("--plan-file", help="apply this plan JSON instead of generating one from flags")
    b.add_argument("--render", metavar="WAV", help="render the song here (relative to export/project folder)")
    b.add_argument("--save", action="store_true", help="save the project after a successful build")
    b.add_argument("--save-as", metavar="FILE", help="save to this relative path instead of in place")
    b.add_argument("--dry-run", action="store_true", help="print the plan and exit without connecting")
    b.add_argument("--allow-existing", action="store_true",
                   help="allow appending to a project that already has channels/clips")

    m = sub.add_parser("mix", help="apply a mix/master profile to an existing project")
    add_common_options(m)
    m.add_argument("--profile", "--style", dest="profile", default="house", choices=STYLE_CHOICES,
                   help="mix profile (default house)")
    m.add_argument("--target-lufs", type=float, help="loudness target (default: profile target)")
    m.add_argument("--render", metavar="WAV", help="render the mixed song here")
    m.add_argument("--save", action="store_true", help="save after mixing")
    m.add_argument("--save-as", metavar="FILE", help="save to this relative path instead of in place")
    return ap


def _plan_from_args(args) -> Dict[str, Any]:
    if getattr(args, "plan_file", None):
        with open(args.plan_file, encoding="utf-8") as f:
            plan = json.load(f)
        return plan
    return build_plan(
        style=args.style, title=args.title, key=args.key, tempo=args.tempo,
        mood=args.mood, template=args.template, target_lufs=args.target_lufs,
        seed=args.seed, author=args.author, swing=args.swing,
    )


def _write_report(path: Optional[str], report: Dict[str, Any]) -> None:
    if not path:
        return
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=2, ensure_ascii=False)


def _print_json(obj: Any) -> None:
    print(json.dumps(obj, indent=2, ensure_ascii=False))


def _make_session(args, *, read_only: bool = False, log=None) -> Session:
    if not args.attach and not args.project:
        raise ProducerError("pass -p/--project FILE (headless) or --attach (running app)")
    return Session(
        args.project, attach=args.attach, endpoint=args.endpoint,
        export_dir=args.export_dir, gridline=args.gridline,
        read_only=read_only, backup=args.backup, verbose=args.verbose, log=log,
    )


def main(argv: Optional[List[str]] = None) -> int:
    ap = build_arg_parser()
    args = ap.parse_args(argv)
    for key, value in (
        ("project", None), ("export_dir", None), ("attach", False), ("endpoint", None),
        ("gridline", None), ("backup", False), ("verbose", False), ("json", False), ("report", None),
    ):
        if not hasattr(args, key):
            setattr(args, key, value)
    log = (lambda msg: print(msg, file=sys.stderr)) if args.verbose else (lambda _msg: None)
    try:
        if args.command == "plan":
            plan = _plan_from_args(args)
            problems = validate_plan(plan)
            if args.plan_out:
                Path(args.plan_out).parent.mkdir(parents=True, exist_ok=True)
                with open(args.plan_out, "w", encoding="utf-8") as f:
                    json.dump(plan, f, indent=2, ensure_ascii=False)
            if args.json:
                _print_json(plan)
            else:
                print(plan_summary(plan))
                print("validation: " + ("OK" if not problems else "; ".join(problems)))
                if args.plan_out:
                    print(f"plan written: {args.plan_out}")
            return 0 if not problems else 1

        if args.command == "analyze":
            # chord_lane (even action=list) is gated by the server's --read-only
            # flag, so analysis opens a normal session and only calls readers.
            with _make_session(args, read_only=False, log=log) as session:
                report = analyze_project(session, measure=not args.no_measure)
            _write_report(args.report, report)
            if args.json:
                _print_json(report)
            else:
                print(format_analysis(report))
            return 0

        if args.command == "produce":
            plan = _plan_from_args(args)
            problems = validate_plan(plan)
            if problems and not args.dry_run:
                raise ProducerError("plan validation failed: " + "; ".join(problems[:5]))
            if args.plan_out and not args.plan_file:
                Path(args.plan_out).parent.mkdir(parents=True, exist_ok=True)
                with open(args.plan_out, "w", encoding="utf-8") as f:
                    json.dump(plan, f, indent=2, ensure_ascii=False)
            if args.dry_run:
                if args.json:
                    _print_json(plan)
                else:
                    print(plan_summary(plan))
                    print("validation: " + ("OK" if not problems else "; ".join(problems)))
                return 0 if not problems else 1
            with _make_session(args, log=log) as session:
                report = apply_production(
                    session, plan, render_path=args.render, save=args.save,
                    save_as=args.save_as, allow_existing=args.allow_existing, log=log,
                )
            _write_report(args.report, report)
            if args.json:
                _print_json(report)
            else:
                print(format_production_report(report))
            return 0 if report.get("ok") else 1

        if args.command == "mix":
            with _make_session(args, log=log) as session:
                report = apply_mix_profile(
                    session, args.profile, target_lufs=args.target_lufs,
                    render_path=args.render, save=args.save, save_as=args.save_as, log=log,
                )
            _write_report(args.report, report)
            if args.json:
                _print_json(report)
            else:
                print(format_production_report(report))
            return 0 if report.get("ok") else 1

        ap.error("unknown command")
    except ProducerError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    except (FileNotFoundError, json.JSONDecodeError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
