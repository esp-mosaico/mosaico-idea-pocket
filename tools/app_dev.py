# SPDX-License-Identifier: Apache-2.0
"""Developer tools for new components and deterministic design reviews."""
from pathlib import Path
import json
import os
import re
import tempfile
from app_catalog import ROOT, APPS, PAGES, TEMPLATES, IDENT, LIMIT, builtin_aliases, catalog, string

TEMPLATES_DIR = ROOT / "tools/templates"


def arguments(commands):
    new = commands.add_parser("new-app", help="create a Pocket component and test")
    new.add_argument("slug")
    new.add_argument("--template", choices=TEMPLATES, default="tool")
    new.add_argument("--category", choices=PAGES, default="tools")
    new.add_argument("--zh")
    new.add_argument("--en")
    new.add_argument("--service", action="store_true")
    new.add_argument("--mcp", action="store_true")
    for cmd in ("preview", "design-check", "gallery"):
        p = commands.add_parser(cmd, help="render and inspect 480x480 bilingual screens")
        if cmd != "gallery":
            p.add_argument("slug", default="all", nargs="?")


def scaffold(args, reserved):
    slug = args.slug
    if not IDENT.fullmatch(slug) or slug in {*reserved, "gallery", "system"}:
        raise ValueError("Use a unique lowercase C identifier (1-23 characters)")
    apps = catalog()
    key = slug.upper()
    title = slug.replace("_", " ").title()
    names = (slug, args.zh or title, args.en or title)
    used = {v.casefold() for a in apps for v in [a["slug"], a["zh"], a["en"], *a.get("aliases", [])]}
    used.update(name.casefold() for group in builtin_aliases() for name in group["names"])
    for name in names:
        string(name)
        if name.casefold() in used:
            raise ValueError(f"Name already in use: {name}")
    if any(a["symbol"] == "mp_app_" + slug for a in apps):
        raise ValueError(f"C symbol already in use: {slug}")
    free = sorted(set(range(36, LIMIT)) - {a["id"] for a in apps})
    if not free:
        raise ValueError("No free app IDs")
    icons = dict(tool="level", dashboard="scope", control="clock", list="calendar", immersive="liquid")
    metadata = dict(id=free[0], slug=slug, zh=names[1], en=names[2], template=args.template,
                    icon=icons[args.template], actions=["status"] if args.mcp else [], service=args.service)
    dest = APPS / args.category / slug
    if dest.exists():
        raise ValueError(f"Already exists: {dest}")
    files = ["app.c", "app_private.h", "view.c", "test.c"]
    if args.service:
        files.append("service.c")
    if args.mcp:
        files.append("mcp.c")
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".scaffold-") as tmp:
        for file in files:
            text = (TEMPLATES_DIR / (file + ".in")).read_text()
            if file == "view.c":
                text = text.replace("@BODY@", (TEMPLATES_DIR / (args.template + ".inc")).read_text().rstrip())
            mcp = ("bool @SLUG@_mcp(mp_ctx_t *, void *, const char *, int32_t, const char *, char *, size_t);"
                   if file == "app_private.h" else "    .on_mcp_cmd = @SLUG@_mcp,")
            text = text.replace("@MCP@", mcp if args.mcp else "")
            (Path(tmp) / file).write_text(text.replace("@SLUG@", slug).replace("@KEY@", key).rstrip() + "\n")
        (Path(tmp) / "app.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=2) + "\n")
        Path(tmp).rename(dest)
    print(f"Created {dest.relative_to(ROOT)} (ID {free[0]})")
    print(f"tools/pocket.py test {slug}\ntools/pocket.py design-check {slug}")


def inspect(args, sim, work, run, configure):
    slug = getattr(args, "slug", "gallery")
    apps = {a["slug"]: a for a in catalog()}
    if slug not in apps and slug not in ("all", "gallery"):
        raise ValueError(f"Unknown application {slug}")
    from PIL import Image, ImageDraw
    configure(args.jobs, "mp_sim_headless", "preview")
    out = work / "screens" / slug
    out.mkdir(parents=True, exist_ok=True)
    issues = []
    paths = []
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        for lang in ("zh", "en"):
            log = run(f"preview-{lang}", sim / "mp_sim_headless", tmp, "inspect", slug, lang,
                      env=dict(os.environ, MP_BFANS_OFFLINE_TEST="1"), quiet=True)
            issues += [f"{lang} {s}" for s in log.read_text().splitlines() if s.startswith("UI:")]
            for file in sorted(Path(tmp).glob("*.ppm")):
                path = out / f"{file.stem}-{lang}.png"
                with Image.open(file) as image:
                    if image.size != (480, 480) or image.getbbox() is None:
                        raise ValueError(f"Invalid screen {file.name}")
                    image.save(path)
                paths.append(path)
                file.unlink()
    if not paths:
        raise ValueError("No screens rendered")
    if slug in ("gallery", "all"):
        columns = 6 if slug == "all" else 4
        w = 192 if slug == "all" else 240
        board = Image.new("RGB", (columns*(w+10), ((len(paths)+columns-1)//columns)*(w+36)), "#181819")
        draw = ImageDraw.Draw(board)
        for i, path in enumerate(paths):
            x, y = i % columns*(w+10)+5, i//columns*(w+36)+5
            with Image.open(path) as image:
                board.paste(image.resize((w, w), Image.Resampling.LANCZOS), (x, y))
            draw.text((x+4,y+w+6), path.stem, fill="white")
        board.save(out / "index.png")
    if args.action == "design-check":
        for a in apps.values():
            if a["slug"] != slug and slug != "all" or a["id"] < 36:
                continue
            for source in a["sources"]:
                if source.name not in ("view.c", "app.c"):
                    continue
                for lineno, line in enumerate(source.read_text().splitlines(), 1):
                    if re.search(r"\bmp_ui_\w+\(.*(?:0x[0-9a-fA-F]{4,}|mp_rgb565)", line):
                        issues.append(f"{source.name}:{lineno} use semantic UI color")
    issues = sorted(set(issues))
    (out / "audit.txt").write_text("".join(f"{s}\n" for s in issues))
    print(f"{len(paths)} screens in {out}")
    if issues:
        print("\n".join(issues[:8]))
        if args.action == "design-check":
            raise ValueError(f"{len(issues)} design issues. See {out}/audit.txt")
