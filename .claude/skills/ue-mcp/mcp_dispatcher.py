"""ATMS UE 5.9 MCP. --stdio starts or joins a shared loopback dispatcher.
Guards Blueprint and DSL edits, object properties, metadata and explicit asset saves.
One session per chat. Pin writes are absolute replacements. The dispatcher
re-reads the pin under the lock before writing. A successful save releases
ownership. Abandoned unsaved edits require review before takeover.
Direct UE connections bypass these locks. No recovery across restarts.
"""
import json
import re
import threading
import hashlib
import os
from pathlib import Path
import socket
import subprocess
import sys
import time
from collections import defaultdict, deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib import request, error

ROOT = Path(__file__).resolve().parents[3]
LOCAL = 'http://127.0.0.1:8018'
PROJECT = hashlib.sha256(str(ROOT).casefold().encode()).hexdigest()[:20]
UE = None
editor_pid = None
last_use = time.monotonic()
# UE 5.9 names. 5.8 used editor_toolset.toolsets.* with snake_case tools.
BP = 'BlueprintToolsets.BlueprintToolset'
DSL = 'BlueprintToolsets.BlueprintDslToolset'
ASSET = 'EditorToolset.AssetToolset'
OBJ = 'EditorToolset.ObjectToolset'
http = request.build_opener(request.ProxyHandler({}))
condition = threading.Condition()
owners = {}
queues = defaultdict(deque)
sessions = {}
cli_sessions = {}
cli_lock = threading.Lock()
pending = {}
wire = threading.Lock()


BP_READ = re.compile(r'(Get|List|Find|Is|Diff)[A-Z]')
DSL_WRITES = ('Write', 'Edit')
ASSET_WRITES = ('SaveAsset', 'UpdateMetadataTags')
OBJ_WRITES = ('SetProperties', 'ResetProperties')
CREATES = ('Create', 'CreateMacroLibrary', 'CreateFromActor')
# These edit a Blueprint that the arguments do not name.
UNTARGETED = ('ApplyInstanceChanges',)
# Adding members does not depend on the graphs that were read before.
ADDITIVE = ('CompileBlueprint', 'AddFunctionGraph', 'AddEventGraph', 'AddVariable',
            'AddEventDispatcher', 'AddStructVariable', 'AddObjectVariable')
REFS = ('blueprint', 'graph', 'node', 'pin', 'inputPin', 'outputPin', 'eventNode',
        'dispatcherGraph', 'commentBox', 'beforeGraph', 'restrictToIslandOf')
LISTS = ('nodes', 'pinnedNodes')
NOT_RUN = 'Not run:'  # UE 5.9 refuses tools during a slow task and changes nothing.
SLOW_TASK_WAIT = 30


def package(path):
    name = path.split('.', 1)[0].split(':', 1)[0]
    if not re.fullmatch(r'(/[\w-]+){2,}', name):
        raise ValueError('Expected absolute UE package path')
    return name


def reference(value):
    if isinstance(value, str):
        return value
    if 'node' in value:
        value = value['node']
    return value['refPath']


def tool_ref(params):
    # UE 5.9 accepts both Tool and Toolset.Tool as the tool name.
    args = params['arguments']
    ts, name = args.get('toolset_name'), args['tool_name']
    if not ts:
        raise ValueError('toolset_name is required')
    return ts, name.rsplit('.', 1)[-1], args.get('arguments') or {}


def guarded(ts, op):
    return ((ts == BP and op not in UNTARGETED) or ts == DSL
            or (ts == ASSET and op in ASSET_WRITES) or (ts == OBJ and op in OBJ_WRITES))


def target(params):
    if params['name'] != 'call_tool':
        raise ValueError('Only call_tool supported')
    ts, op, data = tool_ref(params)
    if (ts == BP and BP_READ.match(op)) or (ts == DSL and op not in DSL_WRITES):
        return {}, op
    if ts == BP and op in CREATES:
        paths = [data['folderPath'].rstrip('/') + '/' + data['assetName']]
    elif ts == BP:
        # Class/struct inputs are dependencies, not targets.
        paths = [reference(data[k]) for k in REFS if data.get(k)]
        paths.extend(reference(n) for k in LISTS for n in data.get(k) or [])
    elif ts == DSL or (ts == ASSET and op in ASSET_WRITES):
        paths = [data['assetPath']]
    elif ts == OBJ and op in OBJ_WRITES:
        paths = [reference(data['instance'])]
    else:
        raise ValueError('Unsupported operation')
    targets = {package(p).casefold(): package(p) for p in paths}
    if len(targets) != 1:
        raise ValueError('Expected exactly one asset to edit or save')
    return targets, op


# Idle ownership expires only between requests. Never interrupt an in-flight call.
LEASE = 70
WAIT = 110
activity = {}
closed = set()
orphaned = set()
reviews = {}
snapshots = {}
previous_graphs = defaultdict(set)
local = threading.local()


def release(key):
    owners.pop(key, None)
    orphaned.discard(key)
    condition.notify_all()


def reclaim(key, path, body, sid):
    owner = owners.get(key)
    if not owner or key in orphaned:
        return
    if owner not in closed and time.monotonic() - activity.get(owner, 0) < LEASE:
        return
    lock = sessions.get(owner)
    if lock and not lock.acquire(False):
        return
    try:
        # A previous pin edit can exist even if is_dirty returned false.
        with wire:
            safe = dirty(body, sid, path) is False and key not in pending
        if safe:
            print('RECOVER CLEAN', key, flush=True)
            release(key)
        else:
            print('PRESERVE UNSAVED', key, flush=True)
            orphaned.add(key)
            condition.notify_all()
    finally:
        if lock:
            lock.release()


def connected():
    sock = getattr(local, 'connection', None)
    if sock is None:
        return True
    import select
    return not select.select([sock], [], [], 0)[0] or bool(sock.recv(1, socket.MSG_PEEK))


def acquire(targets, sid, body):
    # A single blocking request. Waiting never resends a mutation to UE.
    waiting = [k for k in targets if owners.get(k) != sid]
    if not waiting:
        return False
    ticket = object()
    for k in waiting:
        queues[k].append(ticket)
    deadline = time.monotonic() + WAIT
    waited = False
    try:
        while True:
            if not connected():
                raise ValueError('Caller disconnected before acquiring the edit')
            for k in waiting:
                if queues[k][0] is ticket:
                    reclaim(k, targets[k], body, sid)
                if k in orphaned:
                    raise ValueError('UNSAVED_EDIT: do not retry. Use review_blueprint, inspect changes, then resume_blueprint')
            if all(k not in owners and queues[k][0] is ticket for k in waiting):
                break
            if any(owner == sid for owner in owners.values()):
                raise ValueError('Save held packages separately before waiting on another owner')
            if not waited:
                print('WAIT', sid[:6], waiting, flush=True)
                waited = True
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise ValueError('QUEUE_BUSY: not executed. Do not retry automatically. Wait for the active task to finish')
            condition.wait(min(remaining, 2))
        for k in waiting:
            owners[k] = sid
        return waited
    finally:
        for k in waiting:
            queues[k].remove(ticket)
            if not queues[k]:
                del queues[k]
        condition.notify_all()


def locate_editor():
    # Match the exact .uproject, even with multiple versions of UE running.
    script = r"""
    $ErrorActionPreference='Stop'
    $ports=Get-NetTCPConnection -State Listen -LocalPort 8001 -ErrorAction SilentlyContinue
    foreach($p in $ports){
        $ue=Get-CimInstance Win32_Process -Filter "ProcessId=$($p.OwningProcess)"
        if($ue.Name -eq 'UnrealEditor.exe' -and
           $ue.CommandLine.Replace('/','\').ToLowerInvariant().Contains($env:ATMS_UPROJECT.ToLowerInvariant())){
             "$($p.LocalPort) $($p.OwningProcess)"
        }
    }
    """
    env = dict(os.environ, ATMS_UPROJECT=str(ROOT / 'LomCharacterSystem.uproject'))
    result = subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', script],
                            capture_output=True, env=env, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW)
    matches = set(result.stdout.decode('ascii', 'ignore').splitlines())
    if result.returncode or len(matches) != 1:
        raise ValueError('Expected one ATMS editor with MCP on 8001. Check the project path and ModelContextProtocol.StartServer 8001.')
    port, pid = next(iter(matches)).split()
    return 'http://127.0.0.1:' + str(int(port)) + '/mcp', int(pid)


def send(body, sid):
    headers = {'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream'}
    if sid:
        headers['Mcp-Session-Id'] = sid
    req = request.Request(UE, json.dumps(body).encode(), headers)
    with http.open(req, timeout=60) as response:
        content = response.read()
        if 'text/event-stream' in (response.headers.get('Content-Type') or ''):
            # The reply is the event that carries the request id.
            events = [line[5:].strip() for line in content.splitlines() if line.startswith(b'data:')]
            content = next(e for e in reversed(events) if e and json.loads(e).get('id') == body.get('id'))
        return response.status, response.headers.get('Mcp-Session-Id'), content


def not_run(content):
    if NOT_RUN.encode() not in content:
        return False
    result = json.loads(content).get('result', {})
    return bool(result.get('isError')) and result['content'][0]['text'].startswith(NOT_RUN)


def forward(body, sid):
    # Resending is safe only for NOT_RUN: UE states that the call changed nothing.
    deadline = time.monotonic() + SLOW_TASK_WAIT
    while True:
        result = send(body, sid)
        if body['method'] != 'tools/call' or not not_run(result[2]) or time.monotonic() > deadline:
            return result
        time.sleep(.5)


def inspect_value(body, sid, ts, name, **args):
    query = dict(body, params=dict(name='call_tool', arguments=dict(
        toolset_name=ts, tool_name=name, arguments=args)))
    result = json.loads(forward(query, sid)[2])['result']
    if result.get('isError'):
        raise ValueError('Cannot verify ' + name + ': ' + result['content'][0]['text'][:300])
    return json.loads(result['content'][0]['text'])['returnValue']


def dirty(body, sid, path):
    return inspect_value(body, sid, ASSET, 'IsDirty', assetPath=path)


def prepare_save(body, sid, key, path):
    # UE can leave the package clean after a pin-only change. Reapply
    # the current node position to trigger a modification without moving it.
    pin = pending[key]
    if dirty(body, sid, path) is not True:
        node = pin['node']
        info, = inspect_value(body, sid, BP, 'GetNodeInfos', nodes=[node])
        if info['node'] != node:
            raise ValueError('Node changed. Lock retained')
        inspect_value(body, sid, BP, 'SetNodePosition', node=node, pos=info['position'])
        if dirty(body, sid, path) is not True:
            raise ValueError('UE did not mark the pin edit dirty. Lock retained')
        print('MARK DIRTY', key, flush=True)


def graph_paths(data, op):
    paths = set()
    for part in (*REFS[1:], *LISTS):
        refs = data.get(part)
        if not refs:
            continue
        for item in refs if isinstance(refs, list) else [refs]:
            path = reference(item)
            if ':' in path:
                parent, tail = path.split(':', 1)
                paths.add(parent + ':' + tail.split('.', 1)[0])
    if op in ('RemoveFunctionGraph', 'GetGraph') and data.get('graphName'):
        paths.add(reference(data['blueprint']) + ':' + data['graphName'])
    return paths


def asset_ref(path):
    return path if '.' in path else path + '.' + path.rsplit('/', 1)[1]


def dsl_paths(body, sid, data):
    # Scope is empty (whole asset), Graph or Graph/Entry; segments may be backticked.
    scope = re.match(r'`([^`]*)`|([^/]*)', data.get('scope') or '')
    name = scope[1] if scope[1] is not None else scope[2]
    refs = inspect_value(body, sid, BP, 'ListGraphs', blueprint={'refPath': asset_ref(data['assetPath'])})
    return {ref['refPath'] for ref in refs
            if not name or ref['refPath'].rsplit(':', 1)[1].casefold() == name.casefold()}


def touched(body, sid, ts, data, op):
    if ts == DSL:
        return dsl_paths(body, sid, data) if op in ('Read', *DSL_WRITES) else set()
    return graph_paths(data, op) if ts == BP else set()


def snapshot(body, sid, path):
    # DSL omits disconnected nodes. Include all nodes and pin links in the digest.
    graph = {'refPath': path}
    nodes = inspect_value(body, sid, BP, 'FindNodes', graph=graph)
    nodes.sort(key=lambda n: n['refPath'])
    info = inspect_value(body, sid, BP, 'GetNodeInfos', nodes=nodes) if nodes else []
    digest = hashlib.sha256(json.dumps(info, sort_keys=True).encode()).hexdigest()
    return digest, info


def pin_signature(info, pin):
    for node in info:
        if node['node'] == pin['node']:
            for item in node['inputPins']:
                if item['pinId'] == pin:
                    return item['name'], item['typeId'], item.get('connectedPins', [])
    raise ValueError('Pin no longer exists. Read the updated graph before editing')


def refresh(body, sid, ts, data, op, key, waited):
    paths = touched(body, sid, ts, data, op)
    if not paths and waited:
        paths = previous_graphs.get(key, set()).copy()
    for path in sorted(paths):
        if package(path).casefold() != key:
            raise ValueError('Unexpected graph package')
        stamp = sid, path.casefold()
        old = snapshots.get(stamp)
        digest, info = snapshot(body, sid, path)
        print('REREAD', sid[:6], path, flush=True)
        if op == 'SetPinValue':
            pin = data['pin']
            actual = pin_signature(info, pin)
            expected = snapshots.get((sid, json.dumps(pin, sort_keys=True)))
            if (expected is not None and expected != actual) or (waited and expected is None):
                raise ValueError('PIN_CHANGED: inspect GetPinValue before targeting this pin')
        elif op not in ADDITIVE:
            if (old is not None and old != digest) or (waited and old is None):
                raise ValueError('GRAPH_CHANGED: no edit made. Read the affected graph, reconsider the change. Do not retry blindly')
        snapshots[stamp] = digest
    return paths


def view(body, sid, path, graph):
    try:
        return inspect_value(body, sid, DSL, 'Read', assetPath=path,
                             scope='`' + graph.rsplit(':', 1)[1] + '`')['dsl']
    except ValueError as exc:
        # DSL cannot express every node (for example Debug Key). Never block recovery on that.
        return 'DSL unavailable, inspect with FindNodes and GetNodeInfos. ' + str(exc)


def recovery(body, sid, op):
    args = body['params']['arguments']
    path = package(args['asset_path'])
    key = path.casefold()
    bp = {'refPath': asset_ref(path)}
    with condition:
        reclaim(key, path, body, sid)
        if key not in orphaned:
            raise ValueError('No abandoned edit on this package')
        with wire:
            refs = inspect_value(body, sid, BP, 'ListGraphs', blueprint=bp)
            graphs = [item['refPath'] for item in refs]
            focus = previous_graphs.get(key, set()).intersection(graphs) or set(graphs)
            states = {p: snapshot(body, sid, p)[0] for p in sorted(focus)}
            stamp = (owners[key], graphs, states)
            if op == 'review_blueprint':
                views = {p: view(body, sid, path, p) for p in sorted(focus)}
                reviews[sid, key] = stamp
                result = dict(unsaved=True, graphs=graphs, current=views,
                              instruction='Review unsaved changes before resuming. Never discard automatically.')
            else:
                if reviews.pop((sid, key), None) != stamp:
                    raise ValueError('Review the current unsaved Blueprint before taking over')
                owners[key] = sid
                orphaned.remove(key)
                for p, digest in states.items():
                    snapshots[sid, p.casefold()] = digest
                result = dict(resumed=path, saved=False)
                condition.notify_all()
        reply = dict(jsonrpc='2.0', id=body['id'], result=dict(content=[dict(type='text', text=json.dumps(result))]))
        return 200, None, json.dumps(reply).encode()


def dispatch(body, sid):
    method = body['method']
    if method in ('initialize', 'atms/cli'):
        return handle_session(body, sid)
    if not sid or sid not in sessions or sid in closed:
        raise ValueError('Session expired. Initialize a separate session first')
    with sessions[sid]:
        try:
            if method == 'atms/close':
                closed.add(sid)
                return 200, None, b'{}'
            return handle_session(body, sid)
        finally:
            with condition:
                activity[sid] = time.monotonic()
                condition.notify_all()


def handle_session(body, sid):
    global UE, editor_pid
    method = body['method']
    if method == 'atms/cli':
        # Short-lived ue.py processes in one chat must retain their lock owner.
        identity = body['params']['identity']
        with cli_lock:
            current = cli_sessions.get(identity)
            if not current or current not in sessions:
                current = open_session()
                cli_sessions[identity] = current
        return 200, current, b'{}'
    if method == 'initialize':
        with wire:
            url, pid = locate_editor()
            if (pid, url) != (editor_pid, UE):
                if owners:
                    raise ValueError('Editor changed with pending edits. Inspect locks before restarting')
                sessions.clear()
                UE, editor_pid = url, pid
            result = forward(body, None)
            if result[1]:
                sessions[result[1]] = threading.Lock()
            return result
    if not sid or sid not in sessions:
        raise ValueError('Session expired. Initialize a separate session first')
    if method == 'tools/call' and body['params']['name'] in ('review_blueprint', 'resume_blueprint'):
        return recovery(body, sid, body['params']['name'])
    if method not in ('notifications/initialized', 'tools/list', 'ping', 'tools/call'):
        raise ValueError('Unsupported method')
    return handle_tool(body, sid, method)


def handle_tool(body, sid, method):
    if method in ('notifications/initialized', 'tools/list', 'ping') or (
            method == 'tools/call' and body['params']['name'] in ('list_toolsets', 'describe_toolsets', 'describe_tools')):
        with wire:
            return forward(body, sid)
    # Other UE toolsets (including batch scripts) have no reliable target.
    # Serialize their entire call and never enter another session's edit.
    if body['params']['name'] != 'call_tool':
        raise ValueError('Unsupported tool')
    ts, op, data = tool_ref(body['params'])
    if not guarded(ts, op):
        with condition:
            if any(owner != sid for owner in owners.values()):
                raise ValueError('Blueprint edit in progress. Retry this tool after save')
            with wire:
                result = forward(body, sid)
            if ts == ASSET and op in ('Delete', 'ReloadAsset') and 'result' in (reply := json.loads(result[2])):
                # The unsaved edit no longer exists, so there is nothing left to save.
                key = data.get('path' if op == 'Delete' else 'assetPath', '').split('.', 1)[0].casefold()
                if owners.get(key) == sid and not reply['result'].get('isError'):
                    pending.pop(key, None)
                    release(key)
            return result
    targets, op = target(body['params'])
    if not targets:
        with wire:
            result = forward(body, sid)
            if not json.loads(result[2]).get('result', {}).get('isError') and (
                    (ts == DSL and op == 'Read') or
                    (ts == BP and op in ('GetNodeInfos', 'GetPinValue', 'FindNodes'))):
                for path in touched(body, sid, ts, data, op):
                    digest, info = snapshot(body, sid, path)
                    snapshots[sid, path.casefold()] = digest
                    if op == 'GetPinValue':
                        pin = data['pin']
                        snapshots[sid, json.dumps(pin, sort_keys=True)] = pin_signature(info, pin)
            return result
    key = next(iter(targets))
    with condition:
        if orphaned.intersection(targets):
            raise ValueError('UNSAVED_EDIT: review_blueprint then resume_blueprint required')
        fresh = [k for k in targets if owners.get(k) != sid]
        waited = acquire(targets, sid, body)
    sent = False
    try:
        with wire:
            paths = set()
            if fresh and ts in (BP, DSL) and op not in CREATES:
                paths = refresh(body, sid, ts, data, op, key, waited)
            if op == 'SetPinValue':
                pin = data['pin']
                before = inspect_value(body, sid, BP, 'GetPinValue', pin=pin)
            elif op == 'SaveAsset':
                for k, path in targets.items():
                    if k in pending:
                        prepare_save(body, sid, k, path)
            elif fresh and ts in (BP, DSL) and op not in CREATES:
                inspect_value(body, sid, BP, 'ListGraphs', blueprint={'refPath': asset_ref(targets[key])})
            if not connected():
                raise ValueError('Caller disconnected; edit not sent')
            if fresh and op != 'SaveAsset':
                previous_graphs[key].clear()
            previous_graphs[key].update(paths or touched(body, sid, ts, data, op))
            sent = True
            result = forward(body, sid)
            reply = json.loads(result[2])
            if 'error' in reply or reply['result'].get('isError'):
                return result  # UE may have partially applied a failed edit.
            if op == 'SaveAsset':
                if any(dirty(body, sid, p) is not False for p in targets.values()):
                    raise ValueError('UE still reports unsaved changes. Lock retained')
                for k in targets:
                    pending.pop(k, None)
            else:
                if op == 'SetPinValue' and before != data['value']:
                    pending[key] = pin
                print('WRITE', sid[:6], op, key, flush=True)
                return result
        with condition:
            for k in targets:
                release(k)
            condition.notify_all()
            print('RELEASE', sid[:6], list(targets), flush=True)
        return result
    finally:
        if not sent:
            with condition:
                for k in fresh:
                    del owners[k]
                condition.notify_all()


class Proxy(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != '/health' or self.headers.get('Origin'):
            return self.send_error(404)
        self.send_response(200)
        self.end_headers()
        self.wfile.write(json.dumps(dict(project=PROJECT, pid=os.getpid(),
                                         editor=editor_pid, locks=len(owners), abandoned=len(orphaned))).encode())

    def do_POST(self):
        global last_use
        local.connection = self.connection
        last_use = time.monotonic()
        if (self.path != '/mcp' or self.headers.get('Origin') or
                self.headers.get('Host') != '127.0.0.1:8018'):
            return self.send_error(403)
        body = {}
        try:
            size = int(self.headers['Content-Length'])
            if not 0 < size <= 1048576:
                return self.send_error(413)
            body = json.loads(self.rfile.read(size))
            if not isinstance(body, dict):
                return self.send_error(400)
            status, sid, content = dispatch(body, self.headers.get('Mcp-Session-Id'))
        except (ValueError, KeyError, TypeError, IndexError, OSError, subprocess.SubprocessError) as exc:
            if isinstance(exc, error.HTTPError) and exc.code in (400, 404) and 'session' in exc.read().decode('utf-8','replace').lower():
                sessions.pop(self.headers.get('Mcp-Session-Id'), None)
                exc = ValueError('Session expired. Reconnect before retrying')
            status, sid = 200, None
            content = json.dumps(dict(jsonrpc='2.0', id=body.get('id'),
                                      error=dict(code=-32001, message=str(exc)))).encode()
        last_use = time.monotonic()
        self.send_response(status)
        if sid:
            self.send_header('Mcp-Session-Id', sid)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(content)))
        self.end_headers()
        self.wfile.write(content)

    def log_message(self, *args):
        pass


class LocalServer(ThreadingHTTPServer):
    allow_reuse_address = False
    daemon_threads = False

    def server_bind(self):
        if hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def serve():
    try:
        server = LocalServer(('127.0.0.1', 8018), Proxy)
    except OSError:
        # Another chat can win the simultaneous start. The client checks /health.
        return
    with server:
        server.timeout = 2
        while owners or time.monotonic() - last_use < 120:
            server.handle_request()


def ensure_server():
    for attempt in range(60):
        try:
            with http.open(LOCAL + '/health', timeout=2) as response:
                status = json.load(response)
            if status.get('project') != PROJECT:
                raise ValueError('Port 8018 belongs to another ATMS workspace')
            return status
        except error.HTTPError as exc:
            raise ValueError('Port 8018 is occupied by a different service') from exc
        except error.URLError:
            if attempt == 0:
                subprocess.Popen([sys.executable, '-I', '-B', str(Path(__file__).resolve()), '--serve'],
                                 cwd=ROOT, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            time.sleep(.1)
    raise OSError('ATMS dispatcher did not start on 127.0.0.1:8018')


def post(body, sid=None, timeout=160):
    headers = {'Content-Type': 'application/json', 'Accept': 'application/json'}
    if sid:
        headers['Mcp-Session-Id'] = sid
    req = request.Request(LOCAL + '/mcp', json.dumps(body).encode(), headers)
    with http.open(req, timeout=timeout) as response:
        return response.headers.get('Mcp-Session-Id'), response.read().decode('utf-8')


def open_session():
    sid, raw = post(dict(jsonrpc='2.0', id=1, method='initialize', params=dict(
        protocolVersion='2025-03-26', capabilities={}, clientInfo=dict(name='ATMS', version='1'))))
    if not sid:
        raise ValueError(json.loads(raw).get('error', {}).get('message', 'No UE session'))
    post(dict(jsonrpc='2.0', method='notifications/initialized'), sid)
    return sid


def tools():
    # UE 5.9 exposes these meta-tools. Advertise them even before UE starts.
    def schema(name, description, required=(), optional=()):
        types = dict(arguments={'type': 'object'}, include_schemas={'type': 'boolean'})
        names = {'type': 'array', 'items': {'type': 'string'}}
        props = {k: types.get(k, names if k.endswith('_names') else {'type': 'string'}) for k in required + optional}
        return dict(name=name, description=description,
                    inputSchema=dict(type='object', properties=props, required=list(required)))
    return [schema('review_blueprint', 'Inspect an abandoned unsaved edit before takeover.', ('asset_path',)),
            schema('resume_blueprint', 'Take ownership after review, preserving the changes in memory.', ('asset_path',)),
            schema('list_toolsets', 'List ATMS Unreal Editor toolsets.'),
            schema('describe_toolsets', 'Describe toolsets and their tools. Schemas are large: prefer describe_tools.',
                   ('toolset_names',), ('include_schemas',)),
            schema('describe_tools', 'Get argument schemas by full tool name (Toolset.Tool).', ('tool_names',)),
            schema('call_tool', 'Run a tool in the ATMS editor. Save only explicitly edited packages.',
                   ('tool_name', 'toolset_name'), ('arguments',))]


def stdio():
    import atexit
    sid = pid = None
    def close_session():
        if sid:
            try:
                post(dict(jsonrpc='2.0', id=2, method='atms/close'), sid, timeout=2)
            except OSError:
                pass
    atexit.register(close_session)
    for line in sys.stdin.buffer:
        msg = {}
        try:
            msg = json.loads(line)
            if 'id' not in msg:
                continue
            method = msg['method']
            if method == 'initialize':
                pid = ensure_server()['pid']
                version = msg['params']['protocolVersion']
                result = dict(protocolVersion=version, capabilities={'tools': {}},
                              serverInfo=dict(name='atms-unreal', version='1.0'))
            elif method == 'tools/list':
                result = dict(tools=tools())
            elif method == 'ping':
                result = {}
            elif method == 'tools/call':
                current = ensure_server()['pid']
                if not sid or current != pid:
                    sid, pid = open_session(), current
                # Never replay a mutation on transport failure.
                body = dict(msg, params=dict(msg['params']))
                body['params'].pop('_meta', None)
                _, raw = post(body, sid)
                reply = json.loads(raw)
                if 'error' in reply:
                    message = reply['error']['message']
                    if 'session expired' in message.lower() or 'HTTP Error 4' in message:
                        sid = None
                    raise ValueError(message)
                result = reply['result']
            else:
                print(json.dumps(dict(jsonrpc='2.0', id=msg['id'],
                                      error=dict(code=-32601, message='Method not found'))), flush=True)
                continue
            response = dict(jsonrpc='2.0', id=msg['id'], result=result)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            response = dict(jsonrpc='2.0', id=msg.get('id'), error=dict(code=-32001, message=str(exc)))
        print(json.dumps(response), flush=True)


if __name__ == '__main__':
    if '--stdio' in sys.argv:
        stdio()
    else:
        serve()
