"""
MkDocs hooks for the openobsw site (#137). Loaded by `hooks:` in mkdocs.yml;
hooks are part of MkDocs itself, so the site still needs no plugin.

1. Values from source. A page writes `{{ OBSW_SENSOR_FRAME_LEN }}` instead of
   `50`; the value comes from docs/_gen/values.json, which tools/gen_docs.py
   writes from the headers. An unknown key fails the build. Keys are listed in
   values.json; README.md is read on GitHub and keeps plain numbers, which
   gen_docs.py checks instead.

2. Links to files of this repo. Pages link `.../openobsw/blob/main/...`. On a
   Read the Docs build of a release tag those links point at the tag, so the
   v0.20 pages show the v0.20 files after main moves on.
"""

from __future__ import annotations

import json
import os
import re
from pathlib import Path

from mkdocs.exceptions import PluginError

VALUES = Path(__file__).resolve().parents[1] / "docs/_gen/values.json"
KEY_RE = re.compile(r"\{\{\s*([A-Za-z0-9_.]+)\s*\}\}")
REPO_LINK_RE = re.compile(r"(https://github\.com/lipofefeyt/openobsw/(?:blob|tree))/main/")

_values: dict[str, object] = {}


def on_config(config, **kwargs):
    if not VALUES.is_file():
        raise PluginError(f"{VALUES} is missing: run tools/gen_docs.py before mkdocs")
    _values.clear()
    _values.update(json.loads(VALUES.read_text(encoding="utf-8")))
    return config


def on_page_markdown(markdown, page, **kwargs):
    def sub(m: re.Match) -> str:
        key = m.group(1)
        if key not in _values:
            raise PluginError(f"{page.file.src_path}: unknown value {{{{ {key} }}}} "
                              f"(keys: tools/gen_docs.py values())")
        return str(_values[key])

    return KEY_RE.sub(sub, markdown)


def on_page_content(html, **kwargs):
    if os.environ.get("READTHEDOCS_VERSION_TYPE") != "tag":
        return html
    tag = os.environ["READTHEDOCS_GIT_IDENTIFIER"]
    return REPO_LINK_RE.sub(rf"\1/{tag}/", html)
