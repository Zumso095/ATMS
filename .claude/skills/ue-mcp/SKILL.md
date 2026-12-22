---
name: ue-mcp
description: Read or change Unreal assets in ATMS (UE 5.8) via the shared local dispatcher. Use for work inside the open ATMS editor.
---

# Unreal editor MCP, economical mode (ATMS, UE 5.8)

Client: `py -3 -I -B .claude/skills/ue-mcp/ue.py <cmd>` from the ATMS root. In Git Bash prefix `MSYS_NO_PATHCONV=1` for asset paths.
Codex and Claude Code start the local dispatcher automatically. Use the same client through save. Prefer the configured unreal MCP for edits. CLI calls use UE_MCP_CHAT_ID, CODEX_THREAD_ID, CLAUDE_CODE_SESSION_ID or parent shell PID. If the shell changes and no stable ID is available, set a unique UE_MCP_CHAT_ID for the whole task. Never share it between chats.
Use `ue.py who` for diagnostics. Start the ATMS editor on 8000 or 8001 with ModelContextProtocol.StartServer. Never bypass dispatcher locks.

## Token rules
1. **Batch reads only.** Use `ue.py py file.py` for grouped reads. The programmatic tool cannot coordinate individual edits inside a script. Use BlueprintTools directly for changes. Scripts define `def run(): ... return {small dict}` and can use the prelude helper `ue("BP.list_variables", blueprint="/Game/Jelly/X.X")`.
2. **Never dump catalogs or docs.** Do not call `list_toolsets`/`describe_toolset` or `BP.get_graph_dsl_docs` in full. Use the cached catalog: `ue.py find <word>` → tool names, `ue.py tools BP [filter]`, `ue.py sig BP.add_variable` → one line, `ue.py doc BP.add_variable` only when the signature is not enough.
3. **Read narrowly.** `BP.read_graph_dsl` on one graph (`/Game/Jelly/X.X:EventGraph`, a function name; GA graphs are `:Gameplay Ability Graph`), never every graph. Prefer `BP.find_nodes`, `BP.get_connected_subgraph`, `BP.get_node_infos`, and `OBJ.get_properties` with explicit property names.
4. **Edit narrowly.** Prefer direct tools when one call does it (`BP.add_variable`, `add_event`, `add_function_param`, `set_variable_replication`, `connect_pins`, `set_pin_value`, `create_node`, `delete_node`). `BP.write_graph_dsl` rewrites a graph and compiles — use it only for a graph you just read and changed.
5. **Output is capped** at 1500 chars (`--max N`, `--max 0` = unlimited). `{refPath:x}` is shown as `x`, empty fields are dropped; `--raw` turns this off. If output is cut, filter in the script instead of raising the cap.
6. Do not re-read to verify a successful write; check once at the end (`BP.compile_blueprint` or one narrow read).

## Commands
- `call <Alias.tool> '<json>'` or `call X.y @args.json`: one tool call; string paths are auto-wrapped into `{refPath}`.
- `py file.py` / `py -c "code"`: sandboxed tool script (see rule 1).
- `tools`, `sig`, `doc`, `find`: catalog cached for 12 h per project, `refresh` rebuilds it.
- `who`: dispatcher and matching ATMS editor.
- `sym`: not available in 5.8.

Aliases (5.8): BP/DSL (blueprint), ASSET, OBJ, ACTOR, SCENE/LEVEL, APP (PIE, selection, viewport capture), LOG, MAT, MI, SKM, SM, DT, DA, CT, STR, TEX, PRIM, PY, UMG, MVVM, GAS, ATTR, CUE, TAGS, GF, CFG, BT, ST, PHYS, CR, SEQ, SLATE, SEARCH, TEST, PCG (full names in `ue.py`). Tool names are snake_case for editor_toolset ones (`list_graphs`) and PascalCase for others (`UMG.GetWidgets`).

## Not in 5.8
No struct/enum editing, undo history, widget animation, GA-specific tools, console commands/CVars, input injection, Live Coding, scene capture, EQS, or the unreal Python API. Those need the user (or a by-hand step) — say so instead of hunting for a tool. See memory `atms-mcp-bp-editing` for Blueprint DSL pitfalls.

## Known facts
- Read tools can mark assets dirty; save only what was changed (`ASSET.save_assets`).
- `ObjectTools.set_properties` on material expression subobjects returned False while the material was open in the Material Editor.
