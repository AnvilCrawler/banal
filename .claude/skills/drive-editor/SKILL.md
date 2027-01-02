---
name: drive-editor
description: Use for any task that needs a running editor: inspecting or editing scenes, assets and scripts, playing, taking screenshots, reading logs, running project tests, or exporting via BanalCTL or MCP.
status: planned
---

# Drive the editor

## Start and stop
- `BanalCTL start --project <path/Game.bsproj> --headless` waits until the editor is ready.
  Omit `--headless` if a human wants to watch.
- New project: `BanalCTL new <dir> --name <Name>`.
- Stop: `BanalCTL stop` (add `--force` to discard unsaved changes; prefer `project.save` first).
- Endpoint discovery is automatic from the project folder (`.banal/rpc.json`).

## Calling commands
- List commands: `BanalCTL commands [namespace]` (includes JSON Schemas).
- Raw call: `BanalCTL call <method> '<json params>'`, or `@file.json`.
- Generated form: `BanalCTL entity create --Name Player --Components '{"Mesh":{"Mesh":"engine://Meshes/Cube"}}'`.
- Many related edits: use `batch` with `"Atomic": true` and `$ref` (e.g. `{"$ref": "0.ID"}`) to
  wire results together. It is one undo step.
- Long jobs (`asset.import`, `test.run`, `export.build`): `BanalCTL` waits by default.

## References
- Entities: a UUID hex string, `{"Path": "Parent/Child"}`, or `{"Name": "Unique"}`.
- Assets: an assets-relative path (`"Prefabs/Block.prefab"`), a handle, or `engine://...` for built-ins.
- Field names are PascalCase; angles are degrees; distances metres; colours linear RGBA.

## Observation loop (use it after every meaningful change)
1. `BanalCTL logs --level warn` and fix every warning and error you caused.
2. `BanalCTL screenshot --camera Game --out shot.png`, then look at the image.
3. `BanalCTL call scene.tree '{"Components": true}'` to confirm structure.
4. In play mode: `BanalCTL call play.runFrames '{"Frames": 120}'`, then screenshot and logs again.
5. Read game state: `BanalCTL call lua.eval '{"Code": "return Scene.FindByName(\"Board\"):GetScript().Score"}'`.

## Scripts
- Write with `BanalCTL call script.write '{"Path": "Scripts/X.lua", "Source": "..."}'`. The result
  lists syntax errors with line numbers; fix them before playing.
- API reference: `BanalCTL call script.apiReference '{"Module": "Physics"}'`.
- Remember: vector fields are copies; destroy is deferred; one script per entity.

## Undo
Every mutating result has `UndoIndex`. Use `editor.undoTo` to roll back.

## Done when
`log.poll` shows no errors you introduced, screenshots look right, and project tests pass.
