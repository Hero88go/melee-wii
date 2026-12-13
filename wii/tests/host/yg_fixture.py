#!/usr/bin/env python3
"""TEST FIXTURE ONLY: Melee Unlocked's fake YouGame site (tools/yougame_fake/fake_site.py,
rooms and tickets as Melee Unlocked's own tests use them) plus the routes the
native online library uses that it lacks: OAuth device code and refresh
(/oauth/game-client, /oauth/device_authorization, /oauth/token) and the build
lookup (/api/native/builds/by-file). A device code is approved on its second
poll, as if the player typed it on a phone. Never the real site.

usage: yg_fixture.py MU_CHECKOUT --portfile F [--known SHA256 ...]
"""
import hashlib, json, secrets, sys, threading, time
from urllib.parse import parse_qs

mu = sys.argv[1]
sys.argv = [sys.argv[0]] + sys.argv[2:]
sys.path.insert(0, mu + '/tools/yougame_fake')
import fake_site  # noqa: E402

DROP_AFTER = None   # --drop-room-after S: each room socket's first connection is cut after S seconds
if '--drop-room-after' in sys.argv:
    i = sys.argv.index('--drop-room-after')
    DROP_AFTER = float(sys.argv[i + 1])
    del sys.argv[i:i + 2]
dropped = set()
KNOWN = set()
if '--known' in sys.argv:
    i = sys.argv.index('--known')
    KNOWN = set(sys.argv[i + 1:])
    sys.argv = sys.argv[:i]

devices = {}   # device_code -> {'user': str, 'polls': int}
refresh = {}   # refresh token -> user dict
serial = [0]

orig_route = fake_site.Handler.route


def new_user():
    serial[0] += 1
    n = serial[0]
    return {'id': f'user-wii{n}', 'email': f'wii{n}@test', 'code': f'WII#{n}', 'name': f'Wii{n}'}


def tokens(user):
    s = fake_site.STATE
    access = 'acc-' + secrets.token_hex(8)
    ref = 'ref-' + secrets.token_hex(16)
    with s.lock:
        s.users[access] = user
    refresh[ref] = user
    return {'access_token': access, 'refresh_token': ref, 'expires_in': 3600, 'token_type': 'bearer'}


def route(self, method, path, query, headers, body):
    s = fake_site.STATE
    form = {k: v[0] for k, v in parse_qs(body or '').items()}
    if path == '/oauth/game-client':
        s.log(route='game-client', game=query.get('game'))
        return 200, {'client_id': 'cid-' + query.get('game', '')}
    if path == '/oauth/device_authorization' and method == 'POST':
        dc = secrets.token_hex(12)
        devices[dc] = {'polls': 0, 'user': new_user()}
        s.log(route='device-authorization', client=form.get('client_id'))
        return 200, {'device_code': dc, 'user_code': 'TEST-' + dc[:4].upper(), 'verification_uri': 'http://fixture/device',
                     'verification_uri_complete': 'http://fixture/device?c=' + dc, 'expires_in': 600, 'interval': 1}
    if path == '/oauth/token' and method == 'POST':
        g = form.get('grant_type', '')
        if g == 'urn:ietf:params:oauth:grant-type:device_code':
            d = devices.get(form.get('device_code', ''))
            if not d:
                return 400, {'error': 'expired_token'}
            d['polls'] += 1
            if d['polls'] < 2:
                return 400, {'error': 'authorization_pending'}
            del devices[form['device_code']]
            s.log(route='device-approved', user=d['user']['id'])
            return 200, tokens(d['user'])
        if g == 'refresh_token':
            given = form.get('refresh_token', '')
            u = refresh.pop(given, None)   # rotates: the old one is spent
            if u is None and given.startswith('fixture-signed-in:'):
                # a copy signed in before the test (the launcher's YouGame account): a sign-in kept on its card
                name = given.split(':', 1)[1][:24] or 'wii'
                u = {'id': f'user-{name}', 'email': f'{name}@test', 'code': f'{name.upper()[:4]}#1', 'name': name}
            s.log(route='refresh', ok=bool(u))
            return (200, tokens(u)) if u else (400, {'error': 'invalid_grant'})
        return 400, {'error': 'unsupported_grant_type'}
    if path == '/api/native/builds/by-file':
        sha = query.get('sha256', '')
        s.log(route='by-file', slug=query.get('slug'), sha=sha, version=query.get('version'))
        if sha in KNOWN:
            return 200, {'build_id': 'build-' + sha[:8]}
        return 404, {'error': 'Not found'}
    if path == '/api/multiplayer/code' and s.user_for(headers):
        u = s.user_for(headers)
        return 200, {'code': u['code'], 'name': u['name'], 'account': u['id']}
    return orig_route(self, method, path, query, headers, body)


orig_ws = fake_site.Handler.websocket


def websocket(self, sock, path, query, headers):
    key = (path, query.get('ticket', ''))
    if DROP_AFTER is not None and path.startswith('/room/') and key not in dropped:
        dropped.add(key)
        import socket as so, threading

        def cut():
            fake_site.STATE.log(route='fixture-drop', path=path)
            try:
                sock.shutdown(so.SHUT_RDWR)
            except OSError:
                pass
        threading.Timer(DROP_AFTER, cut).start()
    try:
        return orig_ws(self, sock, path, query, headers)
    finally:
        if sock in socks and path.startswith('/room/'):
            c = socks[sock]
            with fake_site.STATE.lock:
                for r in fake_site.STATE.rooms.values():
                    if c in r.get('conns', []):
                        r['conns'] = [x for x in r['conns'] if x is not c]
            ranked_leave(c)


# ---- Ranked: a MODEL of the rooms Worker's ranked set, as Melee Unlocked's yougame_ranked.h describes it
# (rooms/game-lobby.ts): the host's begin starts the match; a game settles when both seats report the same
# outcome (else void); the set's result comes when both send the same finish. Test only, never the real
# server: it checks that the Wii sends what that description asks, in order. Every settled set is logged as
# route=ranked-result with the winner the room recorded.
orig_ticket_route = fake_site.Handler.route


def ranked_route(self, method, path, query, headers, body):
    status, answer = orig_ticket_route(self, method, path, query, headers, body)
    if path == '/api/multiplayer/ticket' and method == 'POST' and status == 200:
        q = json.loads(body or '{}')
        if q.get('ranked') is True or q.get('queue') == 'ranked':
            # the set's contract back, as the ticket route does for a ranked search (Melee Unlocked's bridge
            # sends it inside mpTicket's own fields)
            answer.update({'bestOf': q.get('bestOf', 3), 'winsRequired': q.get('winsRequired', 2),
                           'rulesVersion': q.get('rulesVersion', 'mu-ranked-1'), 'queue': 'ranked'})
            fake_site.STATE.log(route='ranked-ticket', compat=(q.get('lobby') or {}).get('compatibility'),
                                bestOf=q.get('bestOf'), rules=q.get('rulesVersion'))
    return status, answer


socks = {}   # socket -> Conn
orig_conn_init = fake_site.Conn.__init__


def conn_init(self, sock, cid):
    orig_conn_init(self, sock, cid)
    socks[sock] = self


sets = {}    # room code -> the set's state
conn_room = {}   # connection id -> the ranked room it played in


def ranked_frame(conn, m):
    s = fake_site.STATE
    with s.lock:
        code = next((c for c, r in s.rooms.items() if conn in r.get('conns', [])), None)
        if code is None:
            return
        room = s.rooms[code]
        conns = list(room['conns'])
        st = sets.setdefault(code, {'match': None, 'reports': {}, 'settled': {}, 'finish': {}, 'result': False, 'lock': threading.Lock()})
    conn_room[conn.id] = code
    with st['lock']:   # one frame at a time per room, as the Worker settles them
        ranked_frame_locked(conn, m, s, code, room, conns, st)


def ranked_frame_locked(conn, m, s, code, room, conns, st):
    t = m.get('t')
    me = fake_site.player_of(conn.id)
    out = []
    if t == 'begin':
        if conn.id != room.get('host'):
            conn.send({'t': 'refused', 'action': 'begin', 'error': 'Only the host can begin'})
        elif not st['match']:
            st['match'] = 'm-' + code
            out.append({'t': 'start', 'matchId': st['match']})
            s.log(route='ranked-begin', room=code, revision=m.get('revision'))
    elif t in ('game-start', 'game-report', 'finish') and m.get('matchId') != st['match']:
        conn.send({'t': 'refused', 'action': t, 'id': m.get('id'), 'code': 'not_started'})
    elif t == 'game-report':
        gid = m.get('id')
        if gid in st['settled']:
            conn.send({'t': 'refused', 'action': t, 'id': gid, 'code': 'already_recorded'})
        else:
            st['reports'].setdefault(gid, {})[me] = 'void' if m.get('void') else m.get('winner')
            r = st['reports'][gid]
            s.log(route='ranked-report', room=code, id=gid, by=me, outcome=r[me], detail=m.get('detail'))
            if len(r) == 2:
                a, b = r.values()
                players = [fake_site.player_of(c.id) for c in conns]
                if a == b and a != 'void':
                    st['settled'][gid] = a
                    out.append({'t': 'game-result', 'matchId': st['match'], 'id': gid,
                                'ranking': [a] + [p for p in players if p != a]})
                else:
                    st['settled'][gid] = None
                    out.append({'t': 'game-result', 'matchId': st['match'], 'id': gid, 'void': True, 'ranking': players})
                s.log(route='ranked-game', room=code, id=gid, winner=st['settled'][gid])
    elif t == 'finish' and not st['result']:
        st['finish'][me] = 'void' if m.get('void') else m.get('winner')
        if len(st['finish']) == 2:
            a, b = st['finish'].values()
            winner = a if a == b and a != 'void' else None
            st['result'] = True
            out.append({'t': 'result', 'matchId': st['match'], 'queue': 'ranked', 'ranking': [winner] if winner else [],
                        'void': winner is None})
            wins = {}
            for g, w in st['settled'].items():
                if w: wins[w] = wins.get(w, 0) + 1
            s.log(route='ranked-result', room=code, winner=winner, games=len(st['settled']), wins=wins)
    for f in out:
        for c in conns:
            c.send(f)


orig_read_frame = fake_site.read_frame


def read_frame(sock):
    op, data = orig_read_frame(sock)
    if op == 1 and sock in socks:
        try:
            m = json.loads(data.decode('utf-8', 'replace'))
            if m.get('t') in ('begin', 'game-start', 'game-report', 'finish'):
                ranked_frame(socks[sock], m)
        except ValueError:
            pass
    return op, data


def ranked_leave(conn):
    # the Worker's leave rule (MATCH_RECONNECT_MS): a seat gone this long from a started, unfinished set
    # hands it to the seat still there
    s = fake_site.STATE
    code = conn_room.get(conn.id)
    if code is None or not sets[code]['match'] or sets[code]['result']:
        return
    left = fake_site.player_of(conn.id)

    def award():
        st = sets[code]
        with st['lock']:
            if st['result']:
                return
            with s.lock:
                stay = [c for c in s.rooms[code]['conns'] if fake_site.player_of(c.id) != left]
            if not stay:
                return
            winner = fake_site.player_of(stay[0].id)
            st['result'] = True
            s.log(route='ranked-result', room=code, winner=winner, games=len(st['settled']), why='leave rule')
            for c in stay:
                c.send({'t': 'result', 'matchId': st['match'], 'queue': 'ranked', 'ranking': [winner], 'void': False})
    threading.Timer(15.0, award).start()


fake_site.Conn.__init__ = conn_init
fake_site.read_frame = read_frame
fake_site.Handler.route = lambda self, *a: ranked_route(self, *a)
orig_ticket_route = route
fake_site.Handler.websocket = websocket
fake_site.main()
