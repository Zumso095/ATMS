---
name: ue-mcp
description: Read or change Unreal assets in ATMS (UE 5.9) via the shared local dispatcher. Use for work inside the open ATMS editor.
---

# Unreal editor MCP, economical mode (ATMS, UE 5.9)

Client: `py -3 -I -B .claude/skills/ue-mcp/ue.py <cmd>` from the ATMS root. In Git Bash prefix `MSYS_NO_PATHCONV=1` for asset paths.
Codex and Claude Code start the local dispatcher automatically. Use the same client through save. Prefer the configured unreal MCP for edits. CLI calls use UE_MCP_CHAT_ID, CODEX_THREAD_ID, CLAUDE_CODE_SESSION_ID or parent shell PID. If the shell changes and no stable ID is available, set a unique UE_MCP_CHAT_ID for the whole task. Never share it between chats.
Use `ue.py who` for diagnostics. ATMS starts MCP on port 8001 via `Config/DefaultEditorPerProjectUserSettings.ini`. The dispatcher only accepts the matching ATMS editor on 8001. If auto-start fails, check for a port conflict or a user override before running `ModelContextProtocol.StartServer 8001` in the ATMS editor. Never bypass dispatcher locks.

## Token rules
1. **Batch reads only.** Use `ue.py py file.py` for grouped reads. The programmatic tool cannot coordinate individual edits inside a script. Use BlueprintTools directly for changes. Scripts run in the editor's unsandboxed Python, so keep them read-only. Use top-level `await ue("BP.ListVariables", blueprint="/Game/Jelly/X.X")` and end with the expression to return.
2. **Never dump catalogs or docs.** Do not call `list_toolsets`/`describe_toolsets` or `DSL.Docs` in full. Use the cached catalog: `ue.py find <word>` → tool names, `ue.py tools BP [filter]`, `ue.py sig BP.AddVariable` → one line, `ue.py doc BP.AddVariable` only when the signature is not enough.
3. **Read narrowly.** `DSL.Read` with `assetPath` and `scope` = one graph (`EventGraph`, a function name; GA graphs are `Gameplay Ability Graph`) or `Graph/Entry`, never the whole asset. Prefer `BP.FindNodes`, `BP.GetConnectedSubgraph`, `BP.GetNodeInfos`, and `OBJ.GetProperties` with explicit property names.
4. **Edit narrowly.** Prefer direct tools when one call does it (`BP.AddVariable`, `AddEvent`, `AddFunctionParam`, `SetVariableReplication`, `ConnectPins`, `SetPinValue`, `CreateNode`, `DeleteNode`). For text edits use `DSL.Edit` with the `revision` of your last `DSL.Read`; `DSL.Write` is for a large change in a scope you just read. Omitted entries stay.
5. **Output is capped** at 1500 chars (`--max N`, `--max 0` = unlimited). `{refPath:x}` is shown as `x`, empty fields are dropped; `--raw` turns this off. If output is cut, filter in the script instead of raising the cap.
6. Do not re-read to verify a successful write; check once at the end (`BP.CompileBlueprint` or one narrow read).

## Commands
- `call <Alias.tool> '<json>'` or `call X.y @args.json`: one tool call; string paths are auto-wrapped into `{refPath}`.
- `py file.py` / `py -c "code"`: read-only editor Python (see rule 1).
- `tools`, `sig`, `doc`, `find`: catalog cached for 12 h per project, `refresh` rebuilds it.
- `who`: dispatcher and matching ATMS editor.
- `sym <pattern>`: search the `unreal` Python API and registered tools.

Aliases (5.9): BP, DSL (`Read`/`Write`/`Edit`), ABP (anim graph DSL), ASSET, OBJ, ACTOR, SCENE/LEVEL, APP (PIE, selection, viewport), LOG, CON (console, CVars), MAT, MI, SKM, SM, DT, DA, CT, STR, TEX, SND, PRIM, STRUCT, ENUM, UNDO, PY, UMG, MVVM, GA, GAS, ATTR, CUE, TAGS, GF, CFG, BT, EQS, ST, PHYS, CR, SEQ, IKR, SLATE, INPUT, LIVE, CAP, TEST, PCG (full names in `ue.py`). Most tools are PascalCase with camelCase arguments; PY, CR and ST keep snake_case. Check with `ue.py sig`.

## Locks in 5.9
- BP and DSL edits, `OBJ.SetProperties`/`ResetProperties` and `ASSET.UpdateMetadataTags` hold the asset until `ASSET.SaveAsset` (one asset per call). Other toolsets, including MAT, DT and PY, take no lock and are refused while another chat holds an edit.
- `Not run: ... slow task` changed nothing. The dispatcher retries it for 30 s.
- STRUCT, ENUM, GA, `BP.AddInterface` and `BP.SetEventReplication` are new and not tried in this project. Try them on a copy first. See memory `atms-mcp-bp-editing` for Blueprint DSL pitfalls found in 5.8.

## Known facts
- Read tools can mark assets dirty; save only what was changed (`ASSET.SaveAsset`).
- `OBJ.SetProperties` on material expression subobjects returned False while the material was open in the Material Editor.
