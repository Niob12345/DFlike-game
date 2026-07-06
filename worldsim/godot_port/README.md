# Worldforge — Godot port (Variant B: GDExtension)

This wraps the deterministic C++ world-history engine as a **Godot 4 GDExtension**,
so the simulation runs *inside* a Godot desktop app. You pick a map, a seed and a
length, press **Forge world**, and the engine generates the chronicle live — the
same seed always yields the same world (the determinism of the C++ core is kept,
because the C++ code is unchanged; Godot only calls it).

```
godot_port/
├── worldforge/            ← the Godot project (open THIS folder in Godot 4)
│   ├── project.godot
│   ├── main.tscn / main.gd     UI + rendering (calls the Worldforge class)
│   ├── worldforge.gdextension  tells Godot where the compiled library is
│   ├── icon.svg
│   ├── map/*.world             bundled maps (copied to user:// at runtime)
│   └── bin/                    ← compiled libraries land here after building
├── gdextension/           ← the C++ binding (compiles against godot-cpp + ../../src)
│   ├── src/worldforge_node.{h,cpp}   the `Worldforge` class: generate(map,seed,years)
│   ├── src/register_types.{h,cpp}    GDExtension entry point
│   └── SConstruct
└── fetch_godot_cpp.sh     ← clones godot-cpp at the right version
```

## What the extension exposes

A `Worldforge` class (RefCounted) with:

- `generate(map_path: String, seed: int, years: int) -> Dictionary`
  Runs the full simulation and returns a chronicle dictionary mirroring
  `chronicle.json`: `meta` (incl. the Block-K catastrophe counters), `eras`
  (with `tone`), `threats` (each with its dark-host `host` array), `legends`,
  and `faiths`.
- `engine_version() -> String`

GDScript usage:
```gdscript
var wf := Worldforge.new()
var data := wf.generate("/abs/path/world_medium.world", 271828, 3000)
print(data.meta.years, data.eras.size(), data.threats.size())
```

## Build (one-time per platform)

You need: **Godot 4.2+** (editor + matching export templates), **SCons**, and a
C++17 compiler (gcc/clang/MSVC).

```bash
# 1) get the bindings (branch must match your Godot version: 4.2 / 4.3 / 4.4)
./fetch_godot_cpp.sh 4.3

# 2) build the extension (output goes to worldforge/bin/)
cd gdextension
scons platform=linux   target=template_debug      # or template_release
#   platform=windows / macos as needed
```

The build references the engine headers at `../../src` (the repository's
`worldsim/src`), so keep `godot_port/` inside the project tree.

## Run

1. Open **Godot 4**, *Import* the `worldforge/` folder, open the project.
2. Godot loads `worldforge.gdextension` → the `Worldforge` class becomes available.
3. Press **Play** (`main.tscn`). Choose map / seed / years → **Forge world**.

If the class isn't found, the status bar says so — rebuild step 2 and confirm the
library exists under `worldforge/bin/` with the name in `worldforge.gdextension`.

## Export to a standalone program (.exe / .app / binary)

- *Project → Export*, add a preset (Windows/Linux/macOS), build the matching
  `target=template_release` library first so it's present in `bin/`.
- Maps: the app copies bundled `res://map/*.world` to `user://` on first run and
  feeds the engine that real filesystem path, so exported builds work without
  extra steps. (To ship custom maps, drop more `.world` files in `worldforge/map/`.)

## Notes

- Determinism is preserved: the engine is compiled verbatim from `../../src`; the
  binding only reads results out into Godot types. Same seed → same world as the CLI.
- The CLI (`chronicle`) and the HTML viewer remain usable; this is an additional
  front-end, not a replacement.
- To surface more data (sites with dated records, the full per-place history), add
  fields in `worldforge_node.cpp::generate()` the same way `threats`/`legends` are
  built — the engine already holds it all (`e.sites`, `e.recordsAt(id)`).
