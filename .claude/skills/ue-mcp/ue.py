"""Compact client for the Unreal Editor MCP server (ATMS, UE 5.8, port 8001).

Prints short output so as little as possible lands in Claude's context.
Run with: python -I ue.py <command> ...   (see SKILL.md next to this file)
"""
import json, os, sys, time, urllib.request, urllib.error, tempfile

URL = os.environ.get("UE_MCP_URL", "http://127.0.0.1:8001/mcp")
PORT = URL.rsplit(":", 1)[1].split("/")[0]
SIDF = os.path.join(tempfile.gettempdir(), f"ue_mcp_sid_{PORT}.txt")
CATF = os.path.join(tempfile.gettempdir(), f"ue_mcp_catalog_{PORT}.json")

ALIAS = {  # UE 5.8 toolset names (checked against the live ATMS editor 2026-11-30)
    "BP": "editor_toolset.toolsets.blueprint.BlueprintTools",
    "DSL": "editor_toolset.toolsets.blueprint.BlueprintTools",  # read_graph_dsl / write_graph_dsl / get_graph_dsl_docs
    "ASSET": "editor_toolset.toolsets.asset.AssetTools",
    "OBJ": "editor_toolset.toolsets.object.ObjectTools",
    "ACTOR": "editor_toolset.toolsets.actor.ActorTools",
    "SCENE": "editor_toolset.toolsets.scene.SceneTools",
    "LEVEL": "editor_toolset.toolsets.scene.SceneTools",
    "APP": "EditorToolset.EditorAppToolset",
    "LOG": "EditorToolset.LogsToolset",
    "MAT": "editor_toolset.toolsets.material.MaterialTools",
    "MI": "editor_toolset.toolsets.material_instance.MaterialInstanceTools",
    "SKM": "editor_toolset.toolsets.skeletal_mesh.SkeletalMeshTools",
    "SM": "editor_toolset.toolsets.static_mesh.StaticMeshTools",
    "DT": "editor_toolset.toolsets.data_table.DataTableTools",
    "DA": "editor_toolset.toolsets.data_asset.DataAssetTools",
    "CT": "editor_toolset.toolsets.curve_table.CurveTableTools",
    "STR": "editor_toolset.toolsets.string_table.StringTableTools",
    "TEX": "editor_toolset.toolsets.texture.TextureTools",
    "PRIM": "editor_toolset.toolsets.primitive.PrimitiveTools",
    "PY": "editor_toolset.toolsets.programmatic.ProgrammaticToolset",
    "UMG": "UMGToolSet.UMGToolSet",
    "MVVM": "MVVMToolset.MVVMToolset",
    "GAS": "GASToolsets.AbilitySystemInspectorToolset",
    "ATTR": "GASToolsets.AttributeSetToolset",
    "CUE": "GASToolsets.GameplayCueToolset",
    "TAGS": "GameplayTagsToolset.GameplayTagsToolset",
    "GF": "GameFeaturesToolset.GameFeaturesToolset",
    "CFG": "ConfigSettingsToolset.ConfigSettingsToolset",
    "BT": "aimodule_toolset.toolsets.behavior_tree.BehaviorTreeTools",
    "ST": "state_tree_toolset.toolsets.state_tree.StateTreeTools",
    "PHYS": "PhysicsToolsets.PhysicsAssetToolset",
    "CR": "animation_toolset.toolsets.controlrig.ControlRigTools",
    "SEQ": "animation_toolset.toolsets.sequencer.SequencerTools",
    "SLATE": "SlateInspectorToolset.SlateInspectorToolset",
    "SEARCH": "SemanticSearchToolset.SemanticSearchToolset",
    "TEST": "AutomationTestToolset.AutomationTestToolset",
    "PCG": "PCGToolset.PCGToolset",
}
# Not in 5.8: STRUCT, ENUM, UNDO, WANIM, GA (ability graph tools), CON (console), INPUT, LIVE, CAP, EQS, unreal python API.


def _post(body, sid=None, timeout=300):
    h = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
    if sid:
        h["Mcp-Session-Id"] = sid
    req = urllib.request.Request(URL, json.dumps(body).encode(), h)
    r = urllib.request.urlopen(req, timeout=timeout)
    return r.headers.get("Mcp-Session-Id"), r.read().decode("utf-8")


def _new_session():
    sid, _ = _post({"jsonrpc": "2.0", "id": 1, "method": "initialize",
                    "params": {"protocolVersion": "2025-03-26", "capabilities": {},
                               "clientInfo": {"name": "ue.py", "version": "1"}}}, timeout=20)
    _post({"jsonrpc": "2.0", "method": "notifications/initialized"}, sid, timeout=20)
    open(SIDF, "w").write(sid)
    return sid


def _sid():
    try:
        return open(SIDF).read().strip() or _new_session()
    except OSError:
        return _new_session()


def top(name, args, timeout=300):
    """Call a top-level MCP tool. Returns parsed value or {'__error': ...}."""
    for attempt in range(2):
        sid = _sid()
        try:
            _, t = _post({"jsonrpc": "2.0", "id": int(time.time() * 1000) % 10**9, "method": "tools/call",
                          "params": {"name": name, "arguments": args}}, sid, timeout)
        except urllib.error.HTTPError as e:
            if attempt == 0 and e.code in (400, 404):  # stale session
                _new_session(); continue
            return {"__error": f"HTTP {e.code}"}
        except urllib.error.URLError as e:
            return {"__error": f"editor MCP not reachable ({e.reason}); in editor console run ModelContextProtocol.StartServer"}
        j = json.loads(t)
        if "error" in j:
            msg = j["error"].get("message", "")
            if attempt == 0 and "session" in msg.lower():
                _new_session(); continue
            return {"__error": msg}
        res = j["result"]
        txt = res["content"][0]["text"] if res.get("content") else ""
        try:
            out = json.loads(txt)
        except ValueError:
            out = txt
        if res.get("isError"):
            return {"__error": out}
        return out
    return {"__error": "session retry failed"}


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
    for _ in range(60):  # editor busy with a slow task -> nothing changed, wait and retry
        r = top("call_tool", {"toolset_name": ts, "tool_name": tool, "arguments": args}, timeout)
        if isinstance(r, dict) and "slow task" in str(r.get("__error", ""))[:120]:
            time.sleep(3); continue
        break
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


PY_PRELUDE = """import json
_ALIAS = %r
def ue(spec, **kw):
    head, _, tool = spec.rpartition(".")
    r = execute_tool(_ALIAS.get(head, head) + "." + tool, json.dumps(kw))
    try:
        return r["returnValue"]
    except Exception:
        return r
""" % ALIAS


def catalog(refresh=False):
    if not refresh and os.path.exists(CATF) and time.time() - os.path.getmtime(CATF) < 12 * 3600:
        return json.load(open(CATF, encoding="utf-8"))
    import re
    t = top("list_toolsets", {})
    names = list(dict.fromkeys(re.findall(r"^- ([\w.]+):", t if isinstance(t, str) else "", re.M)))
    names = [n for n in names if "." in n]
    cat = {}
    for i in range(0, len(names), 10):
        try:
            d = top("describe_toolsets", {"toolset_names": names[i:i + 10], "include_schemas": True})
        except Exception:
            d = None
        if isinstance(d, dict) and d.get("toolsets"):
            cat.update(d["toolsets"])
        else:  # UE 5.8: only describe_toolset (singular)
            for n in names[i:i + 10]:
                try:
                    one = top("describe_toolset", {"toolset_name": n})
                    cat[n] = one if isinstance(one, dict) else {"raw": one}
                except Exception as e:
                    cat[n] = {"error": str(e)[:200]}
    json.dump(cat, open(CATF, "w", encoding="utf-8"), ensure_ascii=False)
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

    if cmd == "call":  # call BP.ListGraphs '{"blueprint":"/Game/..."}'
        args = load_args(rest[1] if len(rest) > 1 else "")
        emit(call(rest[0], args), limit, raw)
    elif cmd == "py":  # py file.py | py -c "code"
        code = rest[1] if rest[0] == "-c" else open(rest[0], encoding="utf-8").read()
        emit(call("PY.execute_tool_script", {"script": PY_PRELUDE + code}), limit, raw)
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
        print("not available in UE 5.8 (no unreal python API over MCP)"); return
        r = call("PY.search_symbols", {"pattern": rest[0], "max_results": int(rest[1]) if len(rest) > 1 else 15})
        for s in (r.get("symbols", []) if isinstance(r, dict) else []):
            print(s.get("qualified_name"), "::", s.get("signature", "")[:140])
    elif cmd == "who":  # which editor answers on the port
        import subprocess
        ps = ("$c=Get-NetTCPConnection -LocalPort "+PORT+" -State Listen -ErrorAction SilentlyContinue;"
              "if($c){(Get-CimInstance Win32_Process -Filter \"ProcessId=$($c[0].OwningProcess)\").CommandLine}else{'port "+PORT+" closed'}")
        print(subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True).stdout.strip())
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
