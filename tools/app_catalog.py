# SPDX-License-Identifier: Apache-2.0
"""Compile Pocket directory manifests for both IDF and the host."""
import argparse
import json
from pathlib import Path
import re
import zlib

ROOT = Path(__file__).resolve().parents[1]
APPS = ROOT / "main/apps"
PAGES = ("core", "desk", "tools", "games", "focus", "music")
TEMPLATES = ("tool", "dashboard", "control", "list", "immersive")
LIMIT = 48
IDENT = re.compile(r"[a-z][a-z0-9_]{0,22}")


def string(value):
    if (not isinstance(value, str) or not value.strip() or len(value.encode()) > 31
            or re.search(r'["\\\x00-\x1f]', value)):
        raise ValueError(f"Expected a short label without control characters: {value!r}")
    return json.dumps(value, ensure_ascii=False)


def builtin_aliases():
    return json.loads((APPS / "builtin_aliases.json").read_text())


def catalog():
    apps = json.loads((APPS / "builtin.json").read_text())
    for a in apps:
        a["sources"] = [APPS / a["file"]]
    for path in sorted(APPS.glob("*/*/app.json")):
        a = json.loads(path.read_text())
        folder = path.parent
        slug = folder.name
        if not IDENT.fullmatch(slug) or slug != a.get("slug") or folder.parent.name not in PAGES:
            raise ValueError(f"{path}: slug must match its directory in a supported category")
        if a.get("template") not in TEMPLATES or "file" in a:
            raise ValueError(f"{path}: invalid template or file")
        if type(a["id"]) is not int or (a["id"] < 36 and (slug, a["id"]) not in
                                        (("focus", 6), ("fans", 29), ("clock", 3))):
            raise ValueError(f"{path}: IDs 0 through 35 are reserved")
        if type(a.get("service", False)) is not bool:
            raise ValueError(f"{path}: service must be a boolean")
        for key in ("aliases", "actions"):
            if not isinstance(a.get(key, []), list):
                raise ValueError(f"{path}: {key} must be an array")
        a.setdefault("symbol", "mp_app_" + slug)
        a.setdefault("category", PAGES.index(folder.parent.name))
        a.setdefault("order", a["id"])
        a["sources"] = sorted(p for p in folder.glob("*.c") if p.name != "test.c")
        if folder / "app.c" not in a["sources"]:
            raise ValueError(f"{path}: missing app.c")
        if (folder / "test.c").exists():
            a["test"] = folder / "test.c"
        if a.get("service") and folder / "service.c" not in a["sources"]:
            raise ValueError(f"{path}: missing service.c")
        apps.append(a)
    ids, names, symbols, orders = set(), {}, set(), set()
    icons = set(re.findall(r'\bMP_ICO_(\w+)', (ROOT / "main/core/mp_icons.h").read_text())) - {"COUNT"}
    for a in apps:
        num, slug = a["id"], a["slug"]
        if type(num) is not int or not 0 <= num < LIMIT or num in ids:
            raise ValueError(f"{slug}: duplicate or invalid app ID {num}")
        if (type(a["order"]) is not int or a["order"] in orders or
                type(a["category"]) is not int or not 0 <= a["category"] < len(PAGES)):
            raise ValueError(f"{slug}: duplicate order or invalid category")
        if not re.fullmatch(r'mp_app_[a-z0-9_]+', a["symbol"]) or a["symbol"] in symbols:
            raise ValueError(f"{slug}: duplicate or invalid C symbol")
        ids.add(num)
        orders.add(a["order"])
        symbols.add(a["symbol"])
        if a["icon"].upper() not in icons:
            raise ValueError(f"{slug}: unknown icon")
        for name in [slug, a["zh"], a["en"], *a.get("aliases", [])]:
            string(name)
            if names.setdefault(name.casefold(), num) != num:
                raise ValueError(f"{slug}: duplicate application name or alias {name}")
        for action in a.get("actions", []):
            if not IDENT.fullmatch(action):
                raise ValueError(f"{slug}: invalid action {action!r}")
        for p in a["sources"] + ([a["test"]] if "test" in a else []):
            if (not p.is_file() or not re.fullmatch(r'[a-z0-9_]+\.c', p.name)
                    or p.resolve() != p.absolute() or APPS not in p.resolve().parents):
                raise ValueError(f"Invalid app source {p}")
    if not set(range(36)) <= ids:
        raise ValueError("Missing built-in Pocket app")
    by_slug = {a["slug"]: a["id"] for a in apps}
    for group in builtin_aliases():
        owner = by_slug[group["app"]]
        for alias in group["names"]:
            string(alias)
            if names.setdefault(alias.casefold(), owner) != owner:
                raise ValueError(f"{alias!r} is reserved by {group['app']}")
    return sorted(apps, key=lambda a: a["id"])


def generate(dest):
    apps = catalog()
    dest.mkdir(parents=True, exist_ok=True)

    def write(file, lines):
        path = dest / file
        text = "\n".join(lines) + "\n"
        if not path.exists() or path.read_text() != text:
            path.write_text(text)

    defs = ['#pragma once', '#include "mp_app.h"', '#ifdef __cplusplus', 'extern "C" {', '#endif']
    aliases, actions, services, tests, sources, items = [], [], [], [], [], []
    by_slug = {a["slug"]: a["id"] for a in apps}
    for group in builtin_aliases():
        num = by_slug[group["app"]]
        for name in group["names"]:
            aliases.append(f'    {{{string(name.lower())}, {num}, {group["tab"]}}},')
    for a in apps:
        num, slug, sym = a["id"], a["slug"], a["symbol"]
        sources += [f'  "{p}"' for p in a["sources"]]
        if "test" in a:
            tests.append(f'pocket_test(component_{slug} component_{slug} "{a["test"]}")')
        items.append(f'    [{num}] = &{sym},')
        defs.append(f'extern const mp_app_desc_t {sym};')
        if "file" in a:
            continue
        key = slug.upper()
        defs += [f'#define MP_ID_{key} ((mp_app_id_t){num})',
                 f'#define MP_INFO_{key} .id = MP_ID_{key}, .slug = "{slug}", '
                 f'.name_zh = {string(a["zh"])}, .name_en = {string(a["en"])}, '
                 f'.icon = MP_ICO_{a["icon"].upper()}, .page = {num // 6}, .slot = {num % 6}']
        aliases += [f'    {{{string(alias.lower())}, {num}, 0}},' for alias in a.get("aliases", [])]
        if a.get("actions"):
            actions.append(f'    [{num}] = {{.local = "{",".join(a["actions"])}"}},')
        if a.get("service"):
            defs.append(f'extern const mp_service_t mp_service_{slug};')
            services.append(f'    {{{num}, &mp_service_{slug}}},')
    write("mp_components.h", defs + ['#ifdef __cplusplus', '}', '#endif'])
    write("mp_catalog.inc", items)
    write("mp_aliases.inc", aliases)
    write("mp_actions.inc", actions)
    write("mp_services.inc", services)
    write("mp_layout.inc", [f'    {{{a["id"]}, {a["category"]}}},'
                            for a in sorted(apps, key=lambda a: a["order"])])
    write("mp_keys.inc", [f'    [{a["id"]} - MP_APP_COUNT] = {zlib.crc32(a["slug"].encode())}u,'
                          for a in apps if a["id"] >= 36] or ['    0,'])
    write("sources.cmake", ["set(POCKET_APP_SOURCES", *sources, ")"])
    write("tests.cmake", tests)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dest", type=Path)
    try:
        generate(parser.parse_args().dest)
    except (KeyError, ValueError, TypeError, OSError) as err:
        parser.error(str(err))
