"""ATMS UE 5.8 MCP. --stdio starts or joins a shared loopback dispatcher.
UE 5.8 BlueprintTools, object properties, metadata and explicit asset saves.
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
BP = 'editor_toolset.toolsets.blueprint.BlueprintTools'
ASSET = 'editor_toolset.toolsets.asset.AssetTools'
http = request.build_opener(request.ProxyHandler({}))
condition = threading.Condition()
owners = {}
queues = defaultdict(deque)
sessions = {}
cli_sessions = {}
cli_lock = threading.Lock()
pending = {}
wire = threading.Lock()


OBJ = 'editor_toolset.toolsets.object.ObjectTools'
READS = set("""
read_graph_dsl get_graph_dsl_docs list_event_dispatchers get_variable_category
get_variable_replication list_variables get_parent get_pin_value list_component_events
find_node_categories get_node_type_pins find_node_types get_connected_subgraph
find_nodes list_compatible_event_functions get_create_event_function get_node_infos
list_events list_functions get_graph list_graphs get_default_object
""".split())
WRITES = set("""
write_graph_dsl add_event_dispatcher remove_variable set_variable_category
set_variable_replication set_variable_instance_editable add_object_variable
add_struct_variable add_variable set_parent set_pin_value break_pins connect_pins
arrange_nodes set_node_position retarget_node_class remove_node_pin add_node_pin
delete_node create_node add_component_bound_event set_create_event_function
add_object_function_param add_struct_function_param remove_function_param
add_function_param remove_function_graph add_event add_function_graph compile_blueprint create
""".split())


def package(path):
    name = path.split('.', 1)[0].split(':', 1)[0]
    if not re.fullmatch(r'(/\w+){2,}', name):
        raise ValueError('Expected absolute UE package path')
    return name


def reference(value):
    if isinstance(value, str):
        return value
    if 'node' in value:
        value = value['node']
    return value['refPath']


def target(params):
    if params['name'] != 'call_tool':
        raise ValueError('Only call_tool supported')
    args = params['arguments']
    ts, op, data = args['toolset_name'], args['tool_name'], args.get('arguments', {})
    if ((ts == BP and op in READS) or
            (ts == OBJ and op in ('get_properties', 'list_properties', 'get_class', 'search_subclasses')) or
            (ts == ASSET and op in ('is_dirty', 'can_edit_asset', 'get_metadata_tags',
                                    'exists', 'get_asset_class', 'get_asset_tags', 'load_asset'))):
        return {}, op
    if ts == BP and op in WRITES:
        if op == 'create':
            paths = [data['folder_path'].rstrip('/') + '/' + data['asset_name']]
        else:
            # Class/struct inputs are dependencies, not targets.
            paths = [reference(data[k]) for k in ('blueprint', 'graph', 'node', 'pin',
                     'input_pin', 'output_pin') if data.get(k)]
            paths.extend(reference(n) for n in data.get('nodes', []))
    elif ts == OBJ and op in ('set_properties', 'reset_properties'):
        paths = [reference(data['instance'])]
    elif ts == ASSET and op == 'update_metadata_tags':
        paths = [data['asset_path']]
    elif ts == ASSET and op == 'save_assets':
        paths = data['asset_paths']
    else:
        raise ValueError('Unsupported operation')
    targets = {package(p).casefold(): package(p) for p in paths}
    if not targets or (op != 'save_assets' and len(targets) != 1):
        raise ValueError('Expected one Blueprint or an explicit list of assets to save')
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
    $ports=Get-NetTCPConnection -State Listen -LocalPort 8000,8001 -ErrorAction SilentlyContinue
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
        raise ValueError('Expected one ATMS editor with MCP on 8000 or 8001. Check ModelContextProtocol.StartServer')
    port, pid = next(iter(matches)).split()
    return 'http://127.0.0.1:' + str(int(port)) + '/mcp', int(pid)


def forward(body, sid):
    headers = {'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream'}
    if sid:
        headers['Mcp-Session-Id'] = sid
    req = request.Request(UE, json.dumps(body).encode(), headers)
    with http.open(req, timeout=60) as response:
        return response.status, response.headers.get('Mcp-Session-Id'), response.read()


def inspect_value(body, sid, ts, name, **args):
    query = dict(body, params=dict(name='call_tool', arguments=dict(
        toolset_name=ts, tool_name=name, arguments=args)))
    result = json.loads(forward(query, sid)[2])['result']
    if result.get('isError'):
        raise ValueError('Cannot verify ' + name)
    return json.loads(result['content'][0]['text'])['returnValue']


def dirty(body, sid, path):
    return inspect_value(body, sid, ASSET, 'is_dirty', asset_path=path)


def prepare_save(body, sid, key, path):
    # UE 5.8 can leave the package clean after a pin-only change. Reapply
    # the current node position to trigger a modification without moving it.
    pin = pending[key]
    if dirty(body, sid, path) is not True:
        node = pin['node']
        info, = inspect_value(body, sid, BP, 'get_node_infos', nodes=[node])
        if info['node'] != node:
            raise ValueError('Node changed. Lock retained')
        inspect_value(body, sid, BP, 'set_node_position', node=node, pos=info['position'])
        if dirty(body, sid, path) is not True:
            raise ValueError('UE did not mark the pin edit dirty. Lock retained')
        print('MARK DIRTY', key, flush=True)


def graph_paths(data, op):
    paths = set()
    for part in ('graph', 'node', 'input_pin', 'output_pin', 'pin', 'nodes'):
        refs = data.get(part)
        if not refs:
            continue
        for item in refs if isinstance(refs, list) else [refs]:
            path = reference(item)
            if ':' in path:
                parent, tail = path.split(':', 1)
                paths.add(parent + ':' + tail.split('.', 1)[0])
    if op in ('remove_function_graph', 'get_graph') and data.get('graph_name'):
        paths.add(reference(data['blueprint']) + ':' + data['graph_name'])
    return paths


def snapshot(body, sid, path):
    # DSL omits disconnected nodes. Include all nodes and pin links in the digest.
    graph = {'refPath': path}
    nodes = inspect_value(body, sid, BP, 'find_nodes', graph=graph, title='')
    nodes.sort(key=lambda n: n['refPath'])
    info = inspect_value(body, sid, BP, 'get_node_infos', nodes=nodes) if nodes else []
    digest = hashlib.sha256(json.dumps(info, sort_keys=True).encode()).hexdigest()
    return digest, info


def pin_signature(info, pin):
    for node in info:
        if node['node'] == pin['node']:
            for item in node['input_pins']:
                if item['pin_id'] == pin:
                    return item['name'], item['type_id'], item.get('connected_pins', [])
    raise ValueError('Pin no longer exists. Read the updated graph before editing')


def refresh(body, sid, data, op, key, waited):
    paths = graph_paths(data, op)
    if not paths and waited:
        paths = previous_graphs.get(key, set()).copy()
    for path in sorted(paths):
        if package(path).casefold() != key:
            raise ValueError('Unexpected graph package')
        stamp = sid, path.casefold()
        old = snapshots.get(stamp)
        digest, info = snapshot(body, sid, path)
        print('REREAD', sid[:6], path, flush=True)
        if op == 'set_pin_value':
            pin = data['pin']
            actual = pin_signature(info, pin)
            expected = snapshots.get((sid, json.dumps(pin, sort_keys=True)))
            if (expected is not None and expected != actual) or (waited and expected is None):
                raise ValueError('PIN_CHANGED: inspect get_pin_value before targeting this pin')
        elif op not in ('compile_blueprint', 'add_function_graph', 'add_variable',
                         'add_event_dispatcher', 'add_struct_variable', 'add_object_variable'):
            if (old is not None and old != digest) or (waited and old is None):
                raise ValueError('GRAPH_CHANGED: no edit made. Read the affected graph, reconsider the change. Do not retry blindly')
        snapshots[stamp] = digest
    return paths


def recovery(body, sid, op):
    args = body['params']['arguments']
    path = package(args['asset_path'])
    key = path.casefold()
    bp = {'refPath': path + '.' + path.rsplit('/', 1)[1]}
    with condition:
        reclaim(key, path, body, sid)
        if key not in orphaned:
            raise ValueError('No abandoned edit on this package')
        with wire:
            refs = inspect_value(body, sid, BP, 'list_graphs', blueprint=bp)
            graphs = [item['refPath'] for item in refs]
            focus = previous_graphs.get(key, set()).intersection(graphs) or set(graphs)
            states = {p: snapshot(body, sid, p)[0] for p in sorted(focus)}
            stamp = (owners[key], graphs, states)
            if op == 'review_blueprint':
                views = {p: inspect_value(body, sid, BP, 'read_graph_dsl', graph={'refPath': p})
                         for p in sorted(focus)}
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
            method == 'tools/call' and body['params']['name'] in ('list_toolsets','describe_toolset')):
        with wire:
            return forward(body, sid)
    # Other UE toolsets (including batch scripts) have no reliable target.
    # Serialize their entire call and never enter another session's edit.
    args = body['params'].get('arguments', {})
    ts, name = args.get('toolset_name'), args.get('tool_name')
    guarded = (ts == BP or (ts == ASSET and name in ('save_assets', 'update_metadata_tags'))
               or (ts == OBJ and name in ('set_properties', 'reset_properties')))
    if body['params']['name'] == 'call_tool' and not guarded:
        with condition:
            if any(owner != sid for owner in owners.values()):
                raise ValueError('Blueprint edit in progress. Retry this tool after save')
            with wire:
                return forward(body, sid)
    targets, op = target(body['params'])
    data = body['params']['arguments'].get('arguments', {})
    if not targets:
        with wire:
            result = forward(body, sid)
            if ts == BP and op in ('read_graph_dsl', 'get_node_infos', 'get_pin_value', 'find_nodes'):
                for path in graph_paths(data, op):
                    digest, info = snapshot(body, sid, path)
                    snapshots[sid, path.casefold()] = digest
                    if op == 'get_pin_value':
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
            if fresh and ts == BP and op != 'create':
                paths = refresh(body, sid, data, op, key, waited)
            if op == 'set_pin_value':
                pin = data['pin']
                before = inspect_value(body, sid, BP, 'get_pin_value', pin=pin)
            elif op == 'save_assets':
                for k, path in targets.items():
                    if k in pending:
                        prepare_save(body, sid, k, path)
            elif fresh and op != 'create' and body['params']['arguments']['toolset_name'] == BP:
                path = targets[key]
                ref = path + '.' + path.rsplit('/', 1)[1]
                inspect_value(body, sid, BP, 'list_graphs', blueprint={'refPath': ref})
            if not connected():
                raise ValueError('Caller disconnected; edit not sent')
            if fresh and op != 'save_assets':
                previous_graphs[key].clear()
            previous_graphs[key].update(paths or (graph_paths(data, op) if ts == BP else ()))
            sent = True
            result = forward(body, sid)
            reply = json.loads(result[2])
            if 'error' in reply or reply['result'].get('isError'):
                return result  # UE may have partially applied a failed edit.
            if op == 'save_assets':
                value = json.loads(reply['result']['content'][0]['text'])['returnValue']
                if value is not True:
                    return result
                if any(dirty(body, sid, p) is not False for p in targets.values()):
                    raise ValueError('UE still reports unsaved changes. Lock retained')
                for k in targets:
                    pending.pop(k, None)
            else:
                if op == 'set_pin_value' and before != data['value']:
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
    # UE 5.8 exposes these three meta-tools. Advertise them even before UE starts.
    def schema(name, description, required=(), optional=()):
        props = {k: {'type': 'object' if k == 'arguments' else 'string'} for k in required + optional}
        return dict(name=name, description=description,
                    inputSchema=dict(type='object', properties=props, required=list(required)))
    return [schema('review_blueprint', 'Inspect an abandoned unsaved edit before takeover.', ('asset_path',)),
            schema('resume_blueprint', 'Take ownership after review, preserving the changes in memory.', ('asset_path',)),
            schema('list_toolsets', 'List ATMS Unreal Editor toolsets.'),
            schema('describe_toolset', 'Get tool names and argument schemas.', ('toolset_name',)),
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
