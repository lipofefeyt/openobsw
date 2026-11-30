## What and why

Refs #

## Checks

- [ ] Docs: updated, generated from source (`tools/gen_docs.py`), or not affected. Numbers that come from source are written as `{{ key }}` (keys in `docs/_gen/values.json`), not typed
- [ ] `docs/known-limits.md` updated if this adds, fixes or narrows a limit
- [ ] opensvf reads `sim/sensor_inject.h`, `srdb/data/*.yaml`, `contrib/svf_protocol/` and the `icd` and `srdb/*` pages: if this moves or renames one of them, or changes the wire protocol, tell opensvf
