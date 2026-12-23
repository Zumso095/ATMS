"""Compact ATMS UE client. Run py -3 -I -B .claude/skills/ue-mcp/ue.py <command>."""
import hashlib, json, os, sys, time, runpy
from pathlib import Path

bridge = runpy.run_path(str(Path(__file__).with_name('mcp_dispatcher.py')))
CATF = bridge['ROOT'] / 'Saved' / 'ue_mcp_catalog_5.9.json'
identity = (os.getenv('UE_MCP_CHAT_ID') or os.getenv('CODEX_THREAD_ID')
            or os.getenv('CLAUDE_CODE_SESSION_ID') or 'shell-' + str(os.getppid()))
chat = hashlib.sha256(identity.encode()).hexdigest()
session = None

ALIAS = {  # UE 5.9 toolset names (checked against the live ATMS editor 2026-12-23)
    "BP": "BlueprintToolsets.BlueprintToolset",
    "DSL": "BlueprintToolsets.BlueprintDslToolset",
    "ABP": "AnimBlueprintToolset.AnimBlueprintDslToolset",
    "ASSET": "EditorToolset.AssetToolset",
    "OBJ": "EditorToolset.ObjectToolset",
    "ACTOR": "EditorToolset.ActorToolset",
    "SCENE": "EditorToolset.LevelToolset",
    "LEVEL": "EditorToolset.LevelToolset",
    "APP": "EditorToolset.EditorAppToolset",
    "LOG": "Engine.LogSubsystem",
    "CON": "Engine.ConsoleSubsystem",
    "MAT": "EditorToolset.MaterialToolset",
    "MI": "EditorToolset.MaterialInstanceToolset",
    "SKM": "EditorToolset.SkeletalMeshToolset",
    "SM": "EditorToolset.StaticMeshToolset",
    "DT": "EditorToolset.DataTableToolset",
    "DA": "EditorToolset.DataAssetToolset",
    "CT": "EditorToolset.CurveTableToolset",
    "STR": "EditorToolset.StringTableToolset",
    "TEX": "EditorToolset.TextureToolset",
    "SND": "EditorToolset.SoundWaveToolset",
    "PRIM": "EditorToolset.PrimitiveToolset",
    "STRUCT": "EditorToolset.UserDefinedStructToolset",
    "ENUM": "EditorToolset.UserDefinedEnumToolset",
    "UNDO": "EditorToolset.UndoHistoryToolset",
    "PY": "editor_toolset.toolsets.python_scripting.PythonScriptingTools",
    "UMG": "UMGEditor.WidgetBlueprintEditorSubsystem",
    "MVVM": "MVVMToolset.MVVMToolset",
    "GA": "GASToolsets.GameplayAbilityToolset",
    "GAS": "GASToolsets.AbilitySystemInspectorToolset",
    "ATTR": "GASToolsets.AttributeSetToolset",
    "CUE": "GASToolsets.GameplayCueToolset",
    "TAGS": "GameplayTagsToolset.GameplayTagsToolset",
    "GF": "GameFeaturesToolset.GameFeaturesToolset",
    "CFG": "ConfigSettingsToolset.ConfigSettingsToolset",
    "BT": "AIModuleToolset.BehaviorTreeToolset",
    "EQS": "AIModuleToolset.EnvironmentQueryToolset",
    "ST": "state_tree_toolset.state_tree.StateTreeToolset",
    "PHYS": "PhysicsToolsets.PhysicsAssetToolset",
    "CR": "animation_toolset.toolsets.controlrig.ControlRigTools",
    "SEQ": "LevelSequenceEditor.LevelSequenceEditorSubsystem",
    "IKR": "IKRigEditor.IKRetargeterToolset",
    "SLATE": "SlateInspectorToolset.SlateInspectorToolset",
    "INPUT": "InputToolset.InputToolset",
    "LIVE": "LiveCodingToolset.LiveCodingToolset",
    "CAP": "SceneCaptureToolset.SceneCaptureToolset",
    "TEST": "AutomationTestToolset.AutomationTestToolset",
    "PCG": "PCGToolset.PCGToolset",
}


def top(name, args, timeout=300):
    """Reuse the chat's dispatcher session without replaying failed writes."""
    global session
    try:
        if not session:
            bridge['ensure_server']()
            session, raw = bridge['post'](dict(jsonrpc='2.0', id=1, method='atms/cli',
                                              params=dict(identity=chat)))
            if not session:
                return {'__error': json.loads(raw)['error']['message']}
        _, raw = bridge['post'](dict(jsonrpc='2.0', id=time.time_ns() % 1000000000,
                                     method='tools/call', params=dict(name=name, arguments=args)),
                                session, timeout)
        j = json.loads(raw)
        if 'error' in j:
            return {'__error': j['error']['message']}
        result = j['result']
        txt = result['content'][0]['text'] if result.get('content') else ''
        try:
            out = json.loads(txt)
        except ValueError:
            out = txt
        return {'__error': out} if result.get('isError') else out
    except (OSError, ValueError, KeyError) as exc:
        return {'__error': str(exc)}


def resolve(spec):
    """'BP.AddEvent' or 'BlueprintToolsets.BlueprintToolset.AddEvent' -> (toolset, tool)."""
    head, _, tool = spec.rpartition(".")
    return ALIAS.get(head, head), tool


def _wrap(args, props):
    """Let callers pass '/Game/X.X' where the schema wants {'refPath': ...}."""
    for k, v in list(args.items()):
        p = props.get(k, {})
        if isinstance(v, str) and "refPath" in p.get("properties", {}):
            args[k] = {"refPath": v}
        elif isinstance(v, dict) and p.get("type") == "object" and "properties" in p:
            _wrap(v, p["properties"])
        elif isinstance(v, list) and isinstance(p.get("items"), dict):
            ip = p["items"]
            args[k] = [{"refPath": x} if isinstance(x, str) and "refPath" in ip.get("properties", {}) else
                       (_wrap(x, ip.get("properties", {})) or x) if isinstance(x, dict) else x for x in v]
    return args


def call(spec, args=None, timeout=300):
    ts, tool = resolve(spec)
    args = dict(args or {})
    try:
        t = next((t for t in catalog().get(ts, {}).get("tools", []) if t["name"].endswith("." + tool)), None)
        if t:
            _wrap(args, t.get("inputSchema", {}).get("properties", {}))
    except Exception:
        pass
    r = top("call_tool", {"toolset_name": ts, "tool_name": tool, "arguments": args}, timeout)
    if isinstance(r, dict) and set(r) == {"returnValue"}:
        r = r["returnValue"]
    return r


def shrink(v):
    """Collapse {'refPath': x} -> x and drop empty/default noise."""
    if isinstance(v, dict):
        if set(v) == {"refPath"}:
            return v["refPath"]
        return {k: shrink(x) for k, x in v.items() if x not in (None, "", [], {}, False)}
    if isinstance(v, list):
        return [shrink(x) for x in v]
    return v


def emit(v, limit, raw=False):
    if isinstance(v, str):
        s = v
    else:
        s = json.dumps(v if raw else shrink(v), ensure_ascii=False, separators=(",", ":"))
    if limit and len(s) > limit:
        s = s[:limit] + f"...[+{len(s) - limit} chars, use --max 0 or filter]"
    print(s)


def load_args(a):
    if not a:
        return {}
    if a.startswith("@"):
        return json.load(open(a[1:], encoding="utf-8"))
    return json.loads(a)


PY_PRELUDE = """_ALIAS = %r
_REFS = %r
async def ue(spec, **kw):
    head, _, tool = spec.rpartition(".")
    for k in _REFS.intersection(kw):
        v = kw[k]
        kw[k] = {"refPath": v} if isinstance(v, str) else [{"refPath": x} if isinstance(x, str) else x for x in v] if isinstance(v, list) else v
    return await call_tool(_ALIAS.get(head, head) + "." + tool, **kw)
"""


def prelude():
    """ue() for editor scripts. Only names that are object references in every aliased tool are wrapped."""
    refs, other = set(), set()
    cat = catalog()
    for ts in set(ALIAS.values()):
        for t in cat.get(ts, {}).get("tools", []):
            for k, p in t.get("inputSchema", {}).get("properties", {}).items():
                is_ref = any("refPath" in x.get("properties", {}) for x in (p, p.get("items") or {}))
                (refs if is_ref else other).add(k)
    return PY_PRELUDE % (ALIAS, refs - other)


def catalog(refresh=False):
    if not refresh and os.path.exists(CATF) and time.time() - os.path.getmtime(CATF) < 12 * 3600:
        return json.load(open(CATF, encoding="utf-8"))
    import re
    t = top("list_toolsets", {})
    names = list(dict.fromkeys(re.findall(r"^- ([\w.]+):", t if isinstance(t, str) else "", re.M)))
    names = [n for n in names if "." in n]
    reply = top("describe_toolsets", {"toolset_names": names, "include_schemas": True}) if names else t
    if not isinstance(reply, dict) or "toolsets" not in reply:
        # Report it: an empty catalog looks like a missing tool.
        raise SystemExit("Cannot read the tool catalog: " + str(reply)[:300])
    cat = reply["toolsets"]
    if cat and len(cat) == len(names):
        CATF.parent.mkdir(exist_ok=True)
        tmp = CATF.with_suffix(f'.{os.getpid()}.tmp')
        tmp.write_text(json.dumps(cat, ensure_ascii=False), encoding='utf-8')
        os.replace(tmp, CATF)
    return cat


def _ptype(p):
    t = p.get("title") or p.get("type", "?")
    if p.get("type") == "object" and "properties" in p and not str(p.get("title", "")).startswith("/Script"):
        t = "{" + ",".join(p["properties"]) + "}"
    if "enum" in p:
        t = "|".join(p["enum"][:8])
    return t


def sig(tool):
    s = tool.get("inputSchema", {})
    req = set(s.get("required", []))
    ps = ", ".join(f"{k}{'' if k in req else '?'}:{_ptype(p)}" for k, p in s.get("properties", {}).items())
    mode = tool.get("annotations", {}).get("accessMode", "?")[0]
    return f"{tool['name'].split('.')[-1]}[{mode}]({ps})"


def main(argv):
    limit = 1500
    raw = False
    if "--max" in argv:
        i = argv.index("--max"); limit = int(argv[i + 1]); del argv[i:i + 2]
    if "--raw" in argv:
        argv.remove("--raw"); raw = True
    if not argv:
        print(__doc__); return
    cmd, rest = argv[0], argv[1:]

    if cmd in ('review', 'resume'):
        emit(top(cmd + '_blueprint', {'asset_path': rest[0]}), limit, raw)
    elif cmd == "call":  # call BP.ListGraphs '{"blueprint":"/Game/..."}'
        args = load_args(rest[1] if len(rest) > 1 else "")
        emit(call(rest[0], args), limit, raw)
    elif cmd == "py":  # py file.py | py -c "code"
        code = rest[1] if rest[0] == "-c" else open(rest[0], encoding="utf-8").read()
        emit(call("PY.execute_python", {"script": {"content": prelude() + code, "language": "Python"}}), limit, raw)
    elif cmd == "tools":  # tools BP [filter]  -> names only
        ts = ALIAS.get(rest[0], rest[0]); flt = rest[1].lower() if len(rest) > 1 else ""
        tl = catalog().get(ts, {}).get("tools", [])
        print(" ".join(t["name"].split(".")[-1] for t in tl if flt in t["name"].lower()) or "no such toolset/tools")
    elif cmd == "sig":  # sig BP.AddEvent [BP.AddVariable ...] -> compact signature + 1st line of doc
        cat = catalog()
        for spec in rest:
            ts, tool = resolve(spec)
            t = next((t for t in cat.get(ts, {}).get("tools", []) if t["name"].endswith("." + tool)), None)
            print(sig(t) + " -- " + t.get("description", "").split("\n")[0][:160] if t else f"{spec}: not found")
    elif cmd == "doc":  # doc BP.AddVariable -> full description + param docs
        ts, tool = resolve(rest[0])
        t = next((t for t in catalog().get(ts, {}).get("tools", []) if t["name"].endswith("." + tool)), None)
        if not t:
            print("not found"); return
        print(sig(t)); print(t.get("description", ""))
        for k, p in t.get("inputSchema", {}).get("properties", {}).items():
            if p.get("description"):
                print(f"  {k}: {p['description'][:300]}")
    elif cmd == "find":  # find <word>  -> search tool names across all toolsets (cached catalog)
        w = rest[0].lower(); hits = []
        for ts, v in catalog().items():
            a = next((k for k, x in ALIAS.items() if x == ts), ts)
            for t in v.get("tools", []):
                short = t["name"].split(".")[-1]
                if w in short.lower():
                    hits.append((0, f"{a}.{short}"))
                elif w in t.get("description", "")[:200].lower():
                    hits.append((1, f"{a}.{short}"))
        hits.sort()
        print("\n".join(h for _, h in hits[:30]) + ("\n...more, narrow the word" if len(hits) > 30 else ""))
    elif cmd == "sym":  # sym <pattern>  -> unreal python API search, names+signatures only
        r = call("PY.search_symbols", {"pattern": rest[0], "max_results": int(rest[1]) if len(rest) > 1 else 15})
        for s in (r.get("symbols", []) if isinstance(r, dict) else []):
            print(s.get("qualified_name"), "::", s.get("signature", "")[:140])
    elif cmd == "who":
        try:
            print('Dispatcher:', bridge['ensure_server']())
            print('ATMS:', bridge['locate_editor']())
        except (OSError, ValueError) as exc:
            print(exc)
    elif cmd == "refresh":
        print(len(catalog(refresh=True)), "toolsets cached")
    else:
        print("commands: call, py, tools, sig, doc, find, sym, who, refresh")


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except Exception:
        pass
    main(sys.argv[1:])
