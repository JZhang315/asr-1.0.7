"""End-to-end test: real processes, real sockets, and failures on purpose.

Usage: e2e.py <coordinator binary> <match server binary> [scenario ...]
Scenarios are independent: each starts its own processes on free ports.
"""
import base64
import collections
import hashlib
import http.client
import itertools
import json
import os
import queue
import random
import signal
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

COORDINATOR, MATCHSERVER = (os.path.abspath(p) for p in sys.argv[1:3])
ENV = {**os.environ, "WICKFALL_NODE_SECRET": "test-secret-0123456789"}
processes = []


class Process:
    def __init__(self, binary, env=None, **options):
        args = [binary]
        for key, value in options.items():
            args += ["--" + key.replace("_", "-"), str(value)]
        self.p = subprocess.Popen(args, env={**ENV, **(env or {})}, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        processes.append(self)
        self.log = []
        ready = self.p.stdout.readline().split()
        threading.Thread(target=lambda: self.log.extend(self.p.stderr), daemon=True).start()
        assert ready and ready[0] == "ready", f"{binary} did not start: {self.log}"
        self.ports = {k: int(v) for k, v in (part.split("=") for part in ready[1:])}

    def kill(self):
        self.p.kill()
        self.p.wait()


class ServerError(Exception):
    pass


class Conn:
    """A client: pairs replies with requests and keeps up with everything it is told."""

    VERSION = 2

    def __init__(self, port, tls=None, fingerprint=None, source="127.0.0.1"):
        """tls: a context that checks the server, for a coordinator; fingerprint: of a match server."""
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=20, source_address=(source, 0))
        if fingerprint:
            tls = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            tls.check_hostname, tls.verify_mode = False, ssl.CERT_NONE
        if tls:
            self.sock = tls.wrap_socket(self.sock, server_hostname="localhost")
        if fingerprint:
            assert hashlib.sha256(self.sock.getpeercert(True)).hexdigest() == fingerprint, "an impostor"
        self.file = self.sock.makefile("r")
        self.objects = {}
        self.match = None  # MatchFound, completed by ServerConnectionInfo
        self.backlog = []
        self.last_id = 0
        self.last_seq = 0

    def recv(self):
        line = self.file.readline()
        if not line:
            return None
        m = json.loads(line)
        kind = m["msg"]
        self.last_seq = m.get("seq", self.last_seq)
        if kind == "SharedObjects":
            self.objects = {(o["type"], o["id"]): o for o in m["objects"]}
        elif kind == "SharedObjectChanged":
            old = self.objects.get((m["type"], m["id"]))
            assert old is None or m["version"] > old["version"], "object went back in time"
            self.objects[m["type"], m["id"]] = m
        elif kind == "SharedObjectRemoved":
            del self.objects[m["type"], m["id"]]
        elif kind == "MatchFound":
            assert "ticket" not in m and m["players"], m
            self.match = {**m, "state": "placing"}
        elif kind == "ServerConnectionInfo":
            assert self.match and self.match["match"] == m["match"], "connection info for an unknown match"
            self.match = {**self.match, **m, "state": "running"}
        elif kind in ("MatchRewards", "MatchCancelled"):
            self.match = None
        return m

    def send(self, **message):
        if message.get("msg") in ("LoginRequest", "JoinMatch", "ReconnectRequest"):
            message.setdefault("version", self.VERSION)
        self.sock.sendall(json.dumps(message).encode() + b"\n")

    def request(self, msg, /, **fields):
        self.last_id += 1
        self.send(msg=msg, id=self.last_id, **fields)
        while True:
            m = self.recv()
            assert m is not None, f"closed while waiting for the reply to {msg}"
            if m.get("id") == self.last_id and m["msg"] in ("Ok", "Error"):
                if m["msg"] == "Error":
                    raise ServerError(m["code"], m)
                return m
            self.backlog.append(m)

    def fails(self, code, msg, /, **fields):
        try:
            self.request(msg, **fields)
        except ServerError as e:
            assert e.args[0] == code, (msg, code, e.args[0])
            return e.args[1]
        else:
            raise AssertionError(f"{msg} should have failed with {code}")

    def expect(self, msg, **fields):
        while True:
            m = self.backlog.pop(0) if self.backlog else self.recv()
            assert m is not None, f"closed while waiting for {msg}"
            if m["msg"] == msg:
                for key, value in fields.items():
                    assert m.get(key) == value, (key, value, m)
                return m

    def get(self, kind):
        """What is known of the match, or of this client's one object of a kind, or None."""
        if kind == "match":
            return self.match
        found = [o["data"] for (t, _), o in self.objects.items() if t == kind]
        assert len(found) <= 1, found
        return found[0] if found else None

    def wait(self, kind, condition=lambda data: data is not None):
        while not condition(self.get(kind)):
            m = self.recv()
            assert m is not None, f"closed while waiting for {kind}"
            self.backlog.append(m)
        return self.get(kind)

    def wait_match(self):
        return self.wait("match", lambda m: m is not None and m["state"] == "running")

    def close(self):
        self.file.close()
        self.sock.close()


def login(port, name=None, token=None, tls=None):
    c = Conn(port, tls)
    c.me = c.request("LoginRequest", **({"token": token} if token else {"name": name}))
    return c


def join(match):
    c = Conn(match["port"], fingerprint=match.get("fingerprint"))
    c.request("JoinMatch", ticket=match["ticket"])
    return c


PHASES = ["preparation", "combat_init", "combat", "settlement"]


def play(conn):
    """Buy a unit, ready up, repeat until the match is over; returns the result."""
    acted, seq, at = None, None, None
    conn.send(msg="StateRequest")
    queue = conn.backlog
    while True:
        m = queue.pop(0) if queue else conn.recv()
        assert m is not None, "match connection closed early"
        assert m.get("code") != "rate_limited"
        if "seq" in m:
            assert seq is None or m["seq"] == seq + 1, "a replicated message went missing"
            seq = m["seq"]
        if m["msg"] == "MatchResult":
            assert conn.recv() is None
            conn.close()
            return m
        if m["msg"] == "CombatStart":
            assert m["round"] == at[0] and at[1] == "combat"
        if m["msg"] == "RoundResult":
            assert at == (m["round"], "settlement")
        if m["msg"] != "MatchState":
            continue
        now = (m["round"], m["phase"])
        if at is not None and now != at and m["phase"] != "finished":
            i = PHASES.index(at[1])
            assert now == ((at[0], PHASES[i + 1]) if i < 3 else (at[0] + 1, PHASES[0])), (at, now)
        at = now
        if m["phase"] != "preparation" or m["round"] == acted or m["players"][m["seat"]]["place"]:
            continue
        # Rounds take milliseconds here, so stay well under the server's rate limit.
        acted = m["round"]
        conn.send(msg="BuyHero", slot=acted % 5)
        conn.send(msg="SetReady")


def play_all(conns):
    with ThreadPoolExecutor(len(conns)) as pool:
        results = list(pool.map(play, conns))
    for r in results:
        assert sorted(s["place"] for s in r["standings"]) == list(range(1, 9))
    return results


def wait_until(condition, what, timeout=20):
    deadline = time.time() + timeout
    while not condition():
        assert time.time() < deadline, "timed out: " + what
        time.sleep(0.03)


def wait_region(client, region="alpha", available=True):
    wait_until(lambda: {"region": region, "available": available} in client.request("RegionsRequest")["regions"],
               f"region {region} available={available}")


def make_certificate(folder, name):
    files = os.path.join(folder, name + ".pem"), os.path.join(folder, name + ".key")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                    "-nodes", "-days", "2", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                    "-keyout", files[1], "-out", files[0]], check=True, capture_output=True)
    return files


class Cluster:
    def __init__(self, tmp):
        self.tmp = tmp
        self.data = os.path.join(tmp, "profiles.jsonl")
        self.options = dict(data=self.data, moderation=os.path.join(tmp, "moderation.jsonl"), backups=os.path.join(tmp, "backups"), replays=os.path.join(tmp, "replays"), queue_wait_ms=300, node_grace_ms=1500, session_grace_ms=1500)
        self.env = {}
        self.coordinator = Process(COORDINATOR, port=0, node_port=0, **self.options)
        self.port = self.coordinator.ports["clients"]
        self.node_port = self.coordinator.ports["nodes"]

    def restart_coordinator(self):
        self.coordinator = Process(COORDINATOR, env=self.env, port=self.port, node_port=self.node_port, **self.options)

    def use_tls(self, **options):
        """Restart the coordinator with a certificate of its own. Returns what a client needs to trust it."""
        self.certificate, key = make_certificate(self.tmp, "tls")
        self.coordinator.kill()
        self.options.update(tls_cert=self.certificate, tls_key=key, **options)
        self.restart_coordinator()
        return ssl.create_default_context(cafile=self.certificate)

    def fingerprint(self):
        return hashlib.sha256(ssl.PEM_cert_to_DER_cert(open(self.certificate).read())).hexdigest()

    def use_steam(self, steam, **options):
        """Restart the coordinator so that it logs players in through this (fake) Steam."""
        self.coordinator.kill()
        self.options.update(auth="steam", steam_app_id=FakeSteam.APP, steam_host="localhost", steam_port=steam.port,
                            **options)
        self.env = {"WICKFALL_STEAM_KEY": FakeSteam.KEY, "SSL_CERT_FILE": steam.certificate}
        self.restart_coordinator()

    def server(self, name, region="alpha", **options):
        return Process(MATCHSERVER, node=name, region=region, port=0, coordinator_port=self.node_port,
                       **{"workers": 4, "prep_ms": 5000, "combat_init_ms": 0, "settlement_ms": 0,
                          "playback_percent": 0, "join_ms": 2000, **options})

    def players(self, *names):
        out = [login(self.port, n) for n in names]
        wait_region(out[0])
        return out


def lobby(c):
    """Three friends play one private match and are rated for it."""
    c.server("a1"), c.server("a2")
    ann, ben, cat = friends = c.players("Ann", "Ben", "Cat")
    ann.request("CreateLobby", region="alpha")
    code = ann.get("lobby")["code"]
    for friend in (ben, cat):
        friend.request("JoinLobby", code=code)
    ann.wait("lobby", lambda data: len(data["members"]) == 3)
    ben.fails("not_leader", "StartLobby")
    ben.fails("in_lobby", "MatchmakingRequest", region="alpha")
    ann.request("StartLobby")
    found = [f.wait_match() for f in friends]
    assert ann.get("lobby")["state"] == "playing"
    ann.fails("in_match", "LeaveLobby")
    assert len({(m["match"], m["port"]) for m in found}) == 1
    assert len({m["ticket"] for m in found}) == 3
    ann.fails("in_match", "MatchmakingRequest", region="alpha")
    results = play_all([join(m) for m in found])
    assert all(r["standings"] == results[0]["standings"] for r in results)
    places = {s["account"]: s["place"] for s in results[0]["standings"] if "account" in s}
    deltas = []
    for friend in friends:
        place = places[friend.me["account"]]
        over = friend.expect("MatchRewards", place=place)
        profile = friend.get("profile")
        assert profile["rating"] == over["rating"] == 1000 + over["delta"]
        assert (profile["games"], profile["wins"]) == (1, int(place == 1))
        assert profile["recent"][0]["match"] == found[0]["match"]
        assert friend.get("match") is None and friend.get("lobby") is None
        deltas.append((place, over["delta"]))
    deltas.sort()
    assert deltas[0][1] > 0 > deltas[2][1], deltas
    board = [e["rating"] for e in cat.request("LeaderboardRequest")["entries"]]
    assert len(board) == 3 and board == sorted(board, reverse=True)
    assert "token" not in json.dumps(cat.request("ProfileRequest", account=ann.me["account"]))


def party(c):
    """A party queues as one, plays together, moves into lobbies, and passes on its lead."""
    c.server("a1")
    ann, ben, cat = c.players("Ann", "Ben", "Cat")
    ann.request("CreateParty")
    code = ann.get("party")["code"]
    ben.request("JoinParty", code=code)
    cat.fails("no_such_party", "JoinParty", code="nope")
    ann.wait("party", lambda data: len(data["members"]) == 2)
    ben.fails("not_leader", "MatchmakingRequest", region="alpha")
    ann.request("MatchmakingRequest", region="alpha")
    cat.fails("party_queued", "JoinParty", code=code)
    ben.wait("queue")
    found = [ann.wait_match(), ben.wait_match()]
    assert found[0]["match"] == found[1]["match"]
    play_all([join(m) for m in found])
    for member in (ann, ben):
        member.expect("MatchRewards")
        assert len(member.get("party")["members"]) == 2, "the party should outlive the match"

    cat.request("JoinParty", code=code)
    ann.wait("party", lambda data: len(data["members"]) == 3)
    ann.request("CreateLobby", region="alpha")  # everyone comes along
    assert len(cat.wait("lobby")["members"]) == 3
    for member in (ann, ben, cat):
        member.request("LeaveLobby")
    ann.request("KickFromParty", account=ben.me["account"])
    ben.wait("party", lambda data: data is None)
    ann.request("LeaveParty")
    assert cat.wait("party", lambda data: len(data["members"]) == 1)["leader"] == cat.me["account"]


def session(c):
    """A dropped link keeps party and lobby for a while, but not a place in the queue."""
    c.server("a1")
    ann, ben = c.players("Ann", "Ben")
    ann.request("CreateParty")
    ben.request("JoinParty", code=ann.get("party")["code"])
    ann.request("CreateLobby", region="alpha")
    ben.wait("lobby")
    token = ben.me["token"]
    ben.close()
    ben = login(c.port, token=token)
    assert len(ben.get("party")["members"]) == len(ben.get("lobby")["members"]) == 2
    ben2 = login(c.port, token=token)  # the newer login wins
    ben.expect("Error", code="logged_in_elsewhere")
    assert ben.recv() is None
    ben2.request("Ping")
    ben2.close()
    ann.wait("lobby", lambda data: len(data["members"]) == 1)  # after the grace period
    ann.wait("party", lambda data: len(data["members"]) == 1)
    ann.request("LeaveLobby")
    ann.request("MatchmakingRequest", region="alpha")
    ann.request("CancelMatchmaking")
    assert ann.get("queue") is None
    ann.fails("not_queued", "CancelMatchmaking")


def weak_signal(c):
    """What a mobile network does to requests: lost answers, repeats, stragglers. Nothing counts twice."""
    c.options.update(queue_grace_ms=1200, session_grace_ms=2500)
    c.coordinator.kill()
    c.restart_coordinator()
    c.server("a1", prep_ms=1500)

    # Logins overtake each other: the later one stays, and is not told that someone else came.
    ann, = c.players("Ann")
    token = ann.me["token"]
    def attempt(n, client="phone"):
        conn = Conn(c.port)
        conn.me = conn.request("LoginRequest", token=token, client=client, attempt=n)
        return conn
    third = attempt(3)
    ann.expect("Error", code="logged_in_elsewhere")  # she did not say which client she was
    straggler = Conn(c.port)
    straggler.fails("superseded", "LoginRequest", token=token, client="phone", attempt=2)
    third.request("Ping")
    fourth = attempt(4)
    while (m := third.recv()) is not None:  # replaced by herself, so there is nobody to warn
        assert m["msg"] != "Error", m
    other = attempt(1, client="tablet")
    fourth.expect("Error", code="logged_in_elsewhere")

    # A short outage costs neither the place in the queue nor a match with someone missing.
    ben, = c.players("Ben")
    c.server("b1", region="beta", prep_ms=1500)
    wait_region(ben, "beta")
    other.request("MatchmakingRequest", region="beta")
    ticket = next(i for t, i in other.objects if t == "queue")
    other.close()
    time.sleep(0.7)  # past the longest wait: a match would have started by now
    ann = attempt(5)
    assert next(i for t, i in ann.objects if t == "queue") == ticket and ann.get("match") is None, "still in line"
    info = ann.wait_match()

    # Every action is carried out once, however often it has to be sent.
    a = join(info)
    a.expect("ShopState")
    a.request("BuyHero", slot=0, n=1, round=1)
    oil = lambda conn: (conn.backlog.clear(), conn.request("StateRequest"), conn.expect("PlayerState")["oil"])[-1]
    before = oil(a)
    a.send(msg="RerollShop", n=2, round=1)  # the answer never reaches her
    a.close()
    a, straggler = Conn(info["port"]), Conn(info["port"])
    reply = a.request("ReconnectRequest", ticket=info["ticket"], last_seq=0, client="phone", attempt=9)
    assert reply["last_n"] in (1, 2), reply
    straggler.fails("superseded", "ReconnectRequest", ticket=info["ticket"], last_seq=0, client="phone", attempt=8)
    assert straggler.recv() is None
    a.request("BuyHero", slot=0, n=1, round=1)  # would be `empty_slot`, or a second unit
    left = before - 2
    for _ in range(3):
        a.request("RerollShop", n=2, round=1)
        assert oil(a) == left, "a repeated reroll costs nothing"
    a.fails("no_such_unit", "SellHero", uid=999, n=3, round=1)
    a.fails("no_such_unit", "LockShop", n=3, round=1)  # the old answer, not a new attempt
    while a.expect("MatchState")["round"] == 1:
        pass
    a.fails("too_late", "BuyHero", slot=1, n=4, round=1)  # held up until the shop had changed
    a.fails("too_late", "BuyHero", slot=1, n=4, round=2)
    a.request("LockShop", n=5, round=2)
    assert join(info).request("Ping")["msg"] == "Ok"

    # Offline when it ends, and for longer than her session lasts: how it ended is waiting for her.
    ann.close()
    play(join(info))
    time.sleep(2.8)
    for n in (6, 7):  # until she says that she knows
        ann = attempt(n)
        ended = ann.wait("last_match")
        assert ended["match"] == info["match"] and ended["rewards"]["xp"] > 0 and ended["place"] >= 1, ended
    ann.request("MatchEndSeen", match="another")
    assert ann.get("last_match") is not None
    ann.request("MatchEndSeen", match=info["match"])
    assert ann.get("last_match") is None
    ann.close()

    # Away for too long is away.
    ann = attempt(8)
    ann.request("MatchmakingRequest", region="beta")
    c.options["queue_wait_ms"] = 300
    ann.close()
    time.sleep(1.7)
    assert attempt(9).get("queue") is None


def items(c):
    """Loot rounds: creatures to fight, an item to choose, and a hero to wear it. Everyone can see who wears what."""
    c.server("a1", prep_ms=20000)
    ann, = c.players("Ann")
    ann.request("MatchmakingRequest", region="alpha")
    a = join(ann.wait_match())
    first = a.expect("MatchState")
    assert first["loot"] is True and first["opponent"] is None and a.expect("PlayerState")["items"] == []
    catalog = a.request("CatalogRequest")
    assert a.request("CatalogRequest", known=catalog["version"]).get("same") is True
    assert "units" in a.request("CatalogRequest", known="something else")
    a.fails("nothing_to_choose", "ChooseItem", slot=0)
    # A purchase that says what it means never becomes something else.
    offers = a.request("StateRequest") and a.expect("ShopState")["offers"]
    a.fails("offer_changed", "BuyHero", slot=0, **{"def": (offers[0] + 1) % 60})
    a.fails("bad_request", "BuyHero", slot=0, **{"def": "x"})
    a.request("BuyHero", slot=0, **{"def": offers[0]})
    for slot in range(1, 5):
        try:
            a.request("BuyHero", slot=slot)
        except ServerError as e:
            assert e.args[0] == "not_enough_oil"
    a.request("SetReady")
    battle = a.expect("CombatStart")
    foes = [f for f in battle["fighters"] if f["side"] != battle["side"]]
    assert battle["loot"] is True and battle["opponent"] is None and foes
    assert all(catalog["units"][f["def"]]["tier"] == 0 for f in foes), "creatures"
    result = a.expect("RoundResult")
    assert result["loot"] is True and result["opponent"] is None and result["damage"] == 0 and result["place"] == 0

    while a.expect("MatchState")["phase"] != "preparation":
        pass
    a.backlog.clear()
    a.request("StateRequest")
    me = a.expect("PlayerState")
    choices = me["choices"]
    assert len(set(choices)) == len(choices) >= 2 and all(catalog["items"][i]["tier"] == 1 for i in choices)
    a.fails("bad_request", "ChooseItem")
    a.fails("no_such_item", "ChooseItem", slot=7)
    a.fails("offer_changed", "ChooseItem", slot=0, **{"def": choices[1]})
    wearable = next(k for k, i in enumerate(choices) if catalog["items"][i]["kind"] != "crew")
    a.backlog.clear()
    a.request("ChooseItem", slot=wearable, n=50, round=2)
    a.request("ChooseItem", slot=wearable, n=50, round=2)  # sent again: still only one
    me = a.expect("PlayerState")
    assert me["choices"] == [] and me["items"] == [{"id": 1, "def": choices[wearable], "on": None}]

    hero = me["board"][0]["uid"]
    a.fails("bad_request", "EquipItem", uid=hero)
    a.fails("bad_request", "EquipItem", item=1, uid=0)
    a.fails("no_such_item", "EquipItem", item=5, uid=hero)
    a.fails("no_such_unit", "EquipItem", item=1, uid=77)
    a.request("EquipItem", item=1, uid=hero)
    assert a.expect("PlayerState")["items"][0]["on"] == hero
    assert [u["item"] for u in a.request("ScoutPlayer", seat=0)["crew"]].count(choices[wearable]) == 1
    a.request("EquipItem", item=1)
    assert a.expect("PlayerState")["items"][0]["on"] is None
    a.request("EquipItem", item=1, uid=hero)
    a.backlog.clear()
    a.request("SetReady")
    battle = a.expect("CombatStart")
    assert [f["item"] for f in battle["fighters"] if f["side"] == battle["side"]].count(choices[wearable]) == 1


class Web:
    KEY = "monitor-key-0123456789"

    def __init__(self, port):
        self.port = port

    def get(self, path, key=KEY, method="GET", raw=None, body=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        conn.putrequest(method, raw or path, skip_host=False)
        if key is not None:
            conn.putheader("Authorization", "Bearer " + key)
        if body is not None:
            conn.putheader("Content-Length", str(len(body.encode())))
        conn.endheaders(body.encode() if body is not None else None)
        r = conn.getresponse()
        body = r.read()
        conn.close()
        return r.status, dict(r.getheaders()), json.loads(body) if r.getheader("Content-Type") == "application/json" else body

    def status(self):
        code, _, body = self.get("/api/status")
        assert code == 200, body
        return body


def monitor(c):
    """The monitor tells the truth about servers, matches and trouble; only to those who have the key."""
    page = os.path.join(c.tmp, "page")
    os.makedirs(os.path.join(page, "assets"))
    open(os.path.join(page, "index.html"), "w").write("<title>Monitor</title>")
    open(os.path.join(page, "assets", "app-1.js"), "w").write("1")
    open(os.path.join(c.tmp, "secret.txt"), "w").write("not for the web")
    assert "monitor" not in c.coordinator.ports, "off without a key"
    c.coordinator.kill()
    c.options.update(monitor_port=0, monitor_files=page, node_grace_ms=2500)
    c.env = {"WICKFALL_MONITOR_KEY": Web.KEY}
    c.restart_coordinator()
    web = Web(c.coordinator.ports["monitor"])

    # Who gets to see what.
    code, headers, body = web.get("/", key=None)
    assert code == 200 and b"Monitor" in body and "frame-ancestors 'none'" in headers["Content-Security-Policy"]
    code, headers, _ = web.get("/assets/app-1.js", key=None)
    assert code == 200 and headers["Content-Type"].startswith("text/javascript") and "immutable" in headers["Cache-Control"]
    for path in ("/api/status", "/api/history?seconds=900", "/api/nothing"):
        assert web.get(path, key=None)[0] == 401
    began = time.time()
    assert web.get("/api/status", key=Web.KEY[:-1] + "x")[0] == 401 and time.time() - began > 0.9, "guessing is slow"
    for path in ("/../secret.txt", "/assets/../../secret.txt", "/%2e%2e/secret.txt", "http://x/../secret.txt", "/nothing.js"):
        code, _, body = web.get(path, raw=path)
        assert code == 404 and b"not for" not in body, path
    for path in ("/**", "/servers", "//", "//etc/passwd", "/nothing", "http://elsewhere.example/nothing"):  # mistyped: back to the page
        code, headers, _ = web.get(path, key=None, raw=path)
        assert code == 302 and headers["Location"] == "/", path
    for path in ("http://monitor.example:7080/", "http://monitor.example", "https://monitor.example/index.html"):  # through a proxy
        code, _, body = web.get(path, key=None, raw=path)
        assert code == 200 and b"Monitor" in body, path
    assert web.get("http://monitor.example/api/status", key=None, raw="http://monitor.example/api/status")[0] == 401
    for method in ("POST", "DELETE", "PUT"):
        assert web.get("/api/status", method=method)[0] == 405
    assert web.get("/api/history?seconds=5")[0] == 400

    status = web.status()
    assert status["problems"][0]["level"] == "critical" and "No match server" in status["problems"][0]["text"]
    first = c.server("a1", prep_ms=4000, capacity=3)
    c.server("b1", region="beta", capacity=5)
    ann, ben, cat = c.players("Ann", "Ben", "Cat")
    wait_region(ann, "beta")
    status = web.status()
    assert status["problems"] == [], status["problems"]
    assert {s["server"]: s["state"] for s in status["servers"]} == {"a1": "up", "b1": "up"}
    assert status["coordinator"]["online"] == 3 and status["totals"]["logins"] == 3 and status["coordinator"]["login"] == "dev"
    Conn(c.port).fails("bad_token", "LoginRequest", token="nobody")
    assert web.status()["totals"]["failed_logins"] == 1

    # A match, as its server reports it.
    ann.request("CreateLobby", region="alpha")
    ben.request("JoinLobby", code=ann.get("lobby")["code"])
    assert web.status()["coordinator"]["lobbies"] == 1
    ann.request("StartLobby")
    seats = [join(p.wait_match()) for p in (ann, ben)]
    def seen(test):
        s = web.status()
        return s["matches"] and test(s, s["matches"][0], next(x for x in s["servers"] if x["server"] == "a1"))
    wait_until(lambda: seen(lambda s, m, a: m["round"] == 1 and m["phase"] == "preparation" and (m["people"], m["connected"], m["alive"]) == (2, 2, 8)
                            and (a["matches"], a["players"], a["capacity"]) == (1, 2, 3) and a["memory_mb"] > 1), "the match shows up", 8)
    seats[1].close()
    wait_until(lambda: seen(lambda s, m, a: m["connected"] == 1 and a["players"] == 1), "someone is missing", 8)
    text = json.dumps(web.status())
    for secret in ("Ann", ann.me["token"], ann.get("match")["ticket"], Web.KEY, ENV["WICKFALL_NODE_SECRET"]):
        assert secret not in text, "neither names nor secrets"

    # History, for everything, a region, and a server.
    def last(query=""):
        h = web.get("/api/history?seconds=900" + query)[2]
        assert len(h["matches"]) == len(h["online"]) == 180 and h["step"] == 5000
        known = [i for i, v in enumerate(h["matches"]) if v is not None]
        return {k: v[known[-1]] for k, v in h.items() if isinstance(v, list)}
    wait_until(lambda: last()["matches"] == 1, "history", 8)
    assert last()["online"] == 3 and last()["capacity"] == 8
    assert last("&region=beta")["matches"] == 0 and last("&region=beta")["capacity"] == 5
    assert last("&server=a1")["capacity"] == 3
    assert web.get("/api/history?seconds=86400")[2]["step"] == 480000

    # Trouble: a server dies.
    first.kill()
    wait_until(lambda: any(p["level"] == "critical" and p.get("server") == "a1" for p in web.status()["problems"]), "the loss is noticed")
    ann.expect("MatchCancelled", reason="server_lost")
    status = web.status()
    assert status["totals"]["matches_cancelled"] == {"server_lost": 1} and status["matches"] == []
    assert any(e["level"] == "error" and "a1 disconnected" in e["text"] for e in status["events"])
    assert any("1 match cancelled" in p["text"] for p in status["problems"])
    assert [e["at"] for e in status["events"]] == sorted((e["at"] for e in status["events"]), reverse=True)


def read_replay(data):
    """The header, and all lines, as docs/replays.md describes them."""
    assert data[:4] == b"WFR1"
    size = struct.unpack("<I", data[4:8])[0]
    assert zlib.crc32(data[:-4]) == struct.unpack("<I", data[-4:])[0]
    unpack = zlib.decompressobj(-15)
    text = unpack.decompress(data[8 + size:-4])
    assert unpack.eof and not unpack.unused_data
    return json.loads(data[8:8 + size]), [json.loads(line) for line in text.splitlines()]


def replays(c):
    """A finished match can be watched again, and shows exactly what its players saw; but only to them."""
    c.server("a1", prep_ms=1500, combat_init_ms=100, settlement_ms=100, playback_percent=3, battle_chunk_ms=3000)
    ann, ben, cat = c.players("Ann", "Ben", "Cat")
    ann.request("CreateLobby", region="alpha")
    ben.request("JoinLobby", code=ann.get("lobby")["code"])
    ann.request("StartLobby")
    info = ann.wait_match()
    a, b = join(info), join(ben.wait_match())
    ann.fails("no_such_replay", "ReplayRequest", match=info["match"])
    seen, seen_by_ben = record(a), record(b)
    seen.extend(a.backlog)
    seen_by_ben.extend(b.backlog)
    play_all([a, b])
    recent = ann.wait("profile", lambda p: p["games"] == 1)["recent"][0]
    assert recent["match"] == info["match"] and recent["replay"] is True

    def fetch(client, match, begin=b""):
        data = begin
        while True:
            part = client.request("ReplayRequest", match=match, **({"from": len(data)} if data else {}))
            assert part["from"] == len(data)
            data += base64.b64decode(part["data"])
            if len(data) == part["size"]:
                return data
            assert part["data"], "an empty part in the middle"
    file = fetch(ann, info["match"])
    assert len(file) < 300_000 and fetch(ben, info["match"], file[:50_001]) == file, "goes on from anywhere"
    for client, match in ((cat, info["match"]), (ann, "0" * 16), (ann, "../profiles"), (ann, "")):
        client.fails("no_such_replay", "ReplayRequest", match=match)
    ann.fails("no_such_replay", "ReplayRequest", match=info["match"], **{"from": len(file) + 1})
    ann.fails("no_such_replay", "ReplayRequest", match=info["match"], **{"from": -1})

    header, lines = read_replay(file)
    assert header["match"] == info["match"] and [p["name"] for p in header["players"]][:3] == ["Ann", "Ben", "Bot 1"]
    assert header["players"][0]["account"] == ann.me["account"] and "account" not in header["players"][2]
    assert [x["t"] for x in lines] == sorted(x["t"] for x in lines) and lines[-1]["t"] == header["length_ms"]
    assert len(lines[0]["catalog"]["units"]) > 60
    types, statuses = lines[1]["events"], lines[1]["statuses"]

    def states(seat):
        text, out = "", []
        for x in lines:
            if x.get("seat") != seat:
                continue
            if "player" in x:
                text = json.dumps(x["player"], separators=(",", ":"), ensure_ascii=False)
            elif "change" in x:
                front, end, middle = x["change"]
                text = text[:front] + middle + text[len(text) - end:]
            else:
                continue
            out.append(json.loads(text))
        return out
    bare = lambda m: {k: v for k, v in m.items() if k not in ("seq", "id")}
    changes = lambda was, kind: [m for m, _ in itertools.groupby(bare(m) for m in was if m["msg"] == kind)]  # asked for twice is still one
    for seat, was in ((0, seen), (1, seen_by_ben)):
        for live, recorded in ((changes(was, "PlayerState"), states(seat)),
                               (changes(was, "ShopState"), [x["shop"] for x in lines if x.get("seat") == seat and "shop" in x])):
            missing = [m for m, r in zip(live, recorded) if m != r]
            assert len(live) > 10 and live == recorded, (len(live), len(recorded), missing[:1])
        assert [bare(m) for m in was if m["msg"] == "RoundResult"] == [x["result"] for x in lines if x.get("seat") == seat and "result" in x]

    battles = 0
    for start in (m for m in seen if m["msg"] == "CombatStart"):
        told = start["events"] + [e for m in seen if m["msg"] == "CombatEvent" and m["round"] == start["round"] for e in m["events"]]
        r = next(x["battle"] for x in lines if "battle" in x and x["battle"]["round"] == start["round"] and 0 in (x["battle"]["seat"], None if x["battle"]["echo"] else x["battle"]["opponent"]))
        assert r["fighters"] == start["fighters"] and (r["seat"] == 0) == (start["side"] == 0)
        flat, tick, events = iter(r["events"]), 0, []
        for dt in flat:
            tick += dt
            kind = next(flat)
            e = [tick, types[kind // 2], next(flat), next(flat), next(flat), kind % 2 == 1]
            events.append(e + [statuses[next(flat)], next(flat)] if e[1] == "status" else e)
        assert events == told, "the same battle"
        battles += 1
    assert battles > 5
    final = next(m for m in seen if m["msg"] == "MatchResult")
    assert lines[-1]["end"] == {k: final[k] for k in ("match", "rounds", "standings")}

    # They outlive the coordinator, and can be done without.
    folder = c.options["replays"]
    assert os.stat(folder).st_mode & 0o777 == 0o700 and os.stat(os.path.join(folder, info["match"] + ".wfr")).st_mode & 0o777 == 0o600
    c.coordinator.kill()
    c.restart_coordinator()
    assert fetch(login(c.port, token=ann.me["token"]), info["match"]) == file
    c.coordinator.kill()
    c.options["replays"] = ""
    c.restart_coordinator()
    ann = login(c.port, token=ann.me["token"])
    assert ann.get("profile")["recent"][0]["replay"] is False
    ann.fails("no_such_replay", "ReplayRequest", match=info["match"])


def same_name(c):
    """A second match server with the name of a running one is turned away and harms nobody."""
    first = c.server("a1")
    ann, = c.players("Ann")
    ann.request("CreateLobby", region="alpha")
    ann.request("StartLobby")
    info = ann.wait_match()
    second = Process(MATCHSERVER, node="a1", region="alpha", port=0, coordinator_port=c.node_port)
    wait_until(lambda: any("another match server named a1" in line for line in second.log), "the second one is refused")
    play_all([join(info)])
    ann.expect("MatchRewards")
    first.kill()  # now the name is free
    ann.request("CreateLobby", region="alpha")
    wait_until(lambda: any("registered" in line for line in second.log), "the second one takes over", 12)
    ann.request("StartLobby")
    assert ann.wait("match", lambda m: m and m["state"] == "running" and m["match"] != info["match"])["port"] == second.ports["clients"]


def recovery(c):
    """Links drop, then the coordinator dies mid-match; the result still counts, once."""
    c.server("a1")
    ann, = c.players("Ann")
    token = ann.me["token"]
    ann.request("MatchmakingRequest", region="alpha")
    found = ann.wait_match()
    first = join(found)
    first.expect("MatchState", round=1)
    first.close()
    ann.close()
    ann = login(c.port, token=token)
    assert ann.get("match") == found, "a returning player should be sent back to their match"
    second = join(found)

    c.coordinator.kill()
    play_all([second])
    c.restart_coordinator()
    ann = login(c.port, token=token)
    ann.wait("profile", lambda data: data["games"] == 1)
    for _ in range(2):  # and it is still exactly one game after another restart
        c.coordinator.kill()
        c.restart_coordinator()
        assert login(c.port, token=token).get("profile")["games"] == 1
    assert token not in open(c.data).read(), "token stored in the clear"
    assert os.stat(c.data).st_mode & 0o777 == 0o600


def server_loss(c):
    """A match server dies: its players are released and keep their rating."""
    doomed = c.server("b1")
    ann, = c.players("Ann")
    ann.request("MatchmakingRequest", region="alpha")
    assert ann.wait_match()["port"] == doomed.ports["clients"]
    doomed.kill()
    ann.expect("MatchCancelled", reason="server_lost")
    assert ann.get("match") is None
    c.server("b2")
    wait_region(ann)
    ann.request("MatchmakingRequest", region="alpha")
    play_all([join(ann.wait_match())])
    assert ann.expect("MatchRewards")["rating"] == 1000  # alone among bots: no change


def drain(c):
    """A server told to stop finishes its match, takes no new ones, then exits."""
    server = c.server("d1")
    ann, = c.players("Ann")
    ann.request("MatchmakingRequest", region="alpha")
    match = join(ann.wait_match())
    server.p.send_signal(signal.SIGTERM)
    wait_region(ann, available=False)
    assert server.p.poll() is None, "exited with a match still running"
    play_all([match])
    ann.expect("MatchRewards")
    assert server.p.wait(20) == 0


def many_matches(c):
    """Twelve matches at once on four workers, two players in each."""
    server = c.server("a1", workers=4)
    everyone = c.players(*(f"P{i}" for i in range(24)))
    for i in range(0, 24, 2):
        host, guest = everyone[i:i + 2]
        host.request("CreateLobby", region="alpha")
        guest.request("JoinLobby", code=host.get("lobby")["code"])
    for host in everyone[::2]:
        host.request("StartLobby")
    found = [p.wait_match() for p in everyone]
    assert len({m["match"] for m in found}) == 12
    play_all([join(m) for m in found])
    for p in everyone:
        p.expect("MatchRewards")
    assert server.p.poll() is None


def record(conn):
    """Keep a copy of everything this connection receives."""
    seen, receive = [], conn.recv

    def recv():
        m = receive()
        if m is not None:
            seen.append(m)
        return m
    conn.recv = recv
    return seen


def spectators(c):
    """Outsiders and players watch battles that are not theirs, and learn no secrets by it."""
    c.server("a1", max_spectators=1)
    ann, ben, cat, dan = c.players("Ann", "Ben", "Cat", "Dan")
    ann.request("CreateLobby", region="alpha")
    ben.request("JoinLobby", code=ann.get("lobby")["code"])
    cat.fails("not_in_match", "SpectateRequest", account=ann.me["account"])
    ann.request("StartLobby")
    found = [p.wait_match() for p in (ann, ben)]
    ann.fails("in_match", "SpectateRequest", account=ben.me["account"])

    # Cat takes the only place, before the match has even begun.
    first = cat.request("SpectateRequest", account=ann.me["account"])
    early = Conn(first["port"])
    assert early.request("JoinMatch", ticket=first["ticket"])["watching"] == 0
    early.fails("not_started", "WatchPlayer", seat=1)
    dan.fails("spectators_full", "SpectateRequest", account=ben.me["account"])
    dan.fails("not_in_match", "SpectateRequest", account=dan.me["account"])
    a, b = (join(m) for m in found)
    early.expect("SpectatorState", round=1, watching=0)

    # Asking again gives a new ticket, and the old one stops working.
    second = cat.request("SpectateRequest", account=ann.me["account"])
    Conn(first["port"]).fails("bad_ticket", "JoinMatch", ticket=first["ticket"])
    outside = Conn(second["port"])
    outside.request("JoinMatch", ticket=second["ticket"])
    early.expect("Error", code="joined_elsewhere")
    before = outside.expect("SpectatorState")["seq"]
    outside.close()  # drop out and come back: same ticket, and the numbering carries on
    outside = Conn(second["port"])
    seen = record(outside)
    outside.request("JoinMatch", ticket=second["ticket"])
    for msg, fields in (("BuyHero", {"slot": 0}), ("SetReady", {}), ("RerollShop", {}), ("StopWatching", {})):
        outside.fails("spectating", msg, **fields)
    outside.fails("bad_request", "WatchPlayer", seat=8)
    outside.request("WatchPlayer", seat=1)
    outside.expect("SpectatorState", watching=0)
    outside.expect("SpectatorState", watching=1)
    assert outside.request("ScoutPlayer", seat=0)["crew"] == [] and len(outside.request("CatalogRequest")["units"]) > 60

    # Ann keeps an eye on Ben, who is unaware of it.
    a_seen = record(a)
    a.fails("bad_request", "WatchPlayer", seat=0)
    a.request("WatchPlayer", seat=1)

    with ThreadPoolExecutor(1) as pool:
        watching = pool.submit(lambda: outside.expect("MatchResult"))
        results = play_all([a, b])
        final = watching.result()
    assert outside.recv() is None
    assert final["standings"] == results[0]["standings"]
    for s in final["standings"]:
        assert s["won"] + s["lost"] + s["drawn"] == s["last_round"] and len(s["crew"]) <= s["level"] + 1  # with a City Charter
    def ticket_is_void():  # for a moment, a match that has just ended says `match_over`
        try:
            Conn(second["port"]).request("JoinMatch", ticket=second["ticket"])
        except ServerError as e:
            assert e.args[0] in ("match_over", "bad_ticket"), e
            return e.args[0] == "bad_ticket"
    wait_until(ticket_is_void, "the ticket ends with the match")

    text = json.dumps([m for m in seen if m["msg"] in ("SpectatorState", "CombatStart")])
    assert not any(f'"{secret}"' in text for secret in ("oil", "shop", "bench", "you", "uid", "ticket")), "leaked"
    views = [m for m in seen if m["msg"] == "SpectatorState"]
    battles = [m for m in seen if m["msg"] == "CombatStart"]
    numbers = [m["seq"] for m in seen if "seq" in m]
    assert numbers == list(range(before + 1, before + 1 + len(numbers))), numbers
    assert len(numbers) == len(views) + len(battles) + 1  # and the result
    for v in views:
        if v["phase"] == "preparation":
            assert v["players"][v["watching"]]["place"] == 0, "still watching someone who is out"
    looking_at = {v["round"]: v["watching"] for v in views if v["phase"] == "combat"}
    assert {m["round"]: m["seat"] for m in battles} == looking_at and len(battles) == final["rounds"]

    # In each round Ann was in, she saw her own battle and someone else's.
    own = {m["round"] for m in a_seen if m["msg"] == "CombatStart" and m["seat"] == 0}
    other = {m["round"]: m for m in a_seen if m["msg"] == "CombatStart" and m["seat"] != 0}
    assert own and own <= set(other)
    by_round = {m["round"]: m for m in battles}
    same = [r for r in other if other[r]["seat"] == by_round[r]["seat"]]
    assert same and all(other[r]["events"] == by_round[r]["events"] for r in same), "two views of one battle differ"


def battle_streaming(c):
    """Battles are told piece by piece: in time, the same to everyone, and never giving away the end."""
    scale = 0.1  # battles run ten times as fast
    c.server("a1", playback_percent=int(scale * 100), prep_ms=300, combat_init_ms=20, settlement_ms=50)
    ann, ben, cat = c.players("Ann", "Ben", "Cat")
    ann.request("CreateLobby", region="alpha")
    ben.request("JoinLobby", code=ann.get("lobby")["code"])
    ann.request("StartLobby")
    a, b = (join(p.wait_match()) for p in (ann, ben))
    a.request("Ping")
    a.expect("MatchState")
    a.request("WatchPlayer", seat=1)  # Ann watches Ben
    b.expect("MatchState")
    told = {"a": {}, "b": {}}
    late_starts = []

    def follow(conn, name, rounds):
        shopped = 0
        for m in iter(conn.recv, None):
            if m["msg"] == "MatchState" and m["phase"] == "preparation" and m["round"] > shopped:
                shopped = m["round"]
                for slot in range(4):  # battles with nobody in them would be over at once
                    conn.send(msg="BuyHero", slot=slot)
            if m["msg"] not in ("CombatStart", "CombatEvent"):
                if m["msg"] in ("MatchResult",) or (m["msg"] == "MatchState" and m["round"] > rounds):
                    return
                continue
            key = (m["round"], m["seat"])
            story = told[name].setdefault(key, {"events": [], "known": 0, "pieces": 0, "complete": False})
            if m["msg"] == "CombatStart":
                assert story["pieces"] == 0
            assert not story["complete"], "told more after the end"
            assert ("winner" in m) == ("ticks" in m) == m["complete"], m.keys()
            assert all(e[0] <= m["known_ticks"] for e in m["events"])
            assert m["complete"] or m["known_ticks"] * 50 >= m["elapsed_ms"] + 500, "news came too late to show"
            assert m["complete"] or m["known_ticks"] * 50 <= m["elapsed_ms"] + 4600, "told too far ahead"
            story["events"] += m["events"]
            story["pieces"] += 1
            story["known"], story["complete"] = m["known_ticks"], m["complete"]
            story["winner"] = m.get("winner")

    with ThreadPoolExecutor(3) as pool:
        jobs = [pool.submit(follow, a, "a", 5), pool.submit(follow, b, "b", 5)]
        # Cat drops in on Ben somewhere in the middle, again and again.
        for _ in range(12):
            time.sleep(0.23)
            seat = cat.request("SpectateRequest", account=ben.me["account"])
            x = Conn(seat["port"])
            x.request("JoinMatch", ticket=seat["ticket"])
            if x.expect("SpectatorState")["phase"] == "combat":
                m = x.expect("CombatStart")
                late_starts.append(m["elapsed_ms"])
                known = told["b"].get((m["round"], m["seat"]), {"events": []})["events"]
                both = min(len(known), len(m["events"]))
                assert m["events"][:both] == known[:both], "a different story for latecomers"
            x.close()
        for j in jobs:
            j.result()
    assert any(ms > 1000 for ms in late_starts), late_starts
    shared = [k for k in told["a"] if k in told["b"] and told["a"][k]["complete"] and told["b"][k]["complete"]]
    assert len(shared) >= 4, (list(told["a"]), list(told["b"]))
    for k in shared:
        assert told["a"][k]["events"] == told["b"][k]["events"] and told["a"][k]["winner"] == told["b"][k]["winner"]
    assert max(s["pieces"] for s in told["b"].values()) >= 3, "nothing was told in pieces"


def reconnect(c):
    """Coming back costs nothing: what was missed is told again, once, even after the match has ended."""
    c.server("a1", prep_ms=250, combat_init_ms=0, settlement_ms=0)
    ann, ben = c.players("Ann", "Ben")
    ann.request("CreateLobby", region="alpha")
    ben.request("JoinLobby", code=ann.get("lobby")["code"])
    ann.request("StartLobby")
    info = ann.wait_match()
    assert {p["name"] for p in info["players"]} == {"Ann", "Ben"} == {p["name"] for p in ben.wait_match()["players"]}

    x = Conn(info["port"])
    x.fails("join_first", "BuyHero", slot=0)
    for version in (0, 99, None):
        Conn(info["port"]).fails("wrong_version", "JoinMatch", ticket=info["ticket"], version=version)
    Conn(c.port).fails("wrong_version", "LoginRequest", name="Old", version=0)

    a, b = join(info), join(ben.get("match"))
    first = a.expect("RoundResult", round=1)
    seen_until = a.last_seq
    a.close()
    while b.expect("RoundResult")["round"] < 4:  # life goes on without her
        pass
    a = Conn(info["port"])
    a.request("ReconnectRequest", ticket=info["ticket"], last_seq=seen_until)
    state = [a.expect(part) for part in ("MatchState", "PlayerState", "ShopState")]
    told = []
    while not told or told[-1]["round"] < state[0]["round"]:
        told.append(a.expect("RoundResult"))
    assert [r["round"] for r in told] == list(range(2, told[-1]["round"] + 1)), told
    assert len(told) >= 3 and all(r["seq"] > seen_until for r in told)
    a.close()

    # Without saying how much one has seen, only what matters now is sent.
    a = join(info)
    now = a.expect("MatchState")["round"]
    assert a.expect("RoundResult")["round"] >= now
    a.close()

    ann.expect("MatchRewards")  # it ended while she was away
    for how, missed in (("ReconnectRequest", {"last_seq": told[-1]["seq"]}), ("JoinMatch", {})):
        a = Conn(info["port"])
        assert a.request(how, ticket=info["ticket"], **missed)["over"] is True
        rounds = []
        while (m := a.recv())["msg"] == "RoundResult":
            rounds.append(m["round"])
        mine = m["standings"][0]
        assert len(m["standings"]) == 8 and mine["name"] == "Ann" and a.recv() is None
        # How her last rounds went, too, if she says what she knows.
        assert rounds == (list(range(told[-1]["round"] + 1, mine["last_round"] + 1)) if missed else []), rounds
    Conn(info["port"]).fails("bad_ticket", "ReconnectRequest", ticket="0" * 32)


def state_updates(c):
    """A request is answered with what it changed, and nothing else."""
    c.server("a1", prep_ms=8000)
    ann, = c.players("Ann")
    ann.request("MatchmakingRequest", region="alpha")
    a = join(ann.wait_match())
    parts = {name: a.expect(name) for name in ("MatchState", "PlayerState", "ShopState")}
    assert parts["MatchState"]["follows"] == 2
    assert "oil" not in json.dumps(parts["MatchState"]) and parts["PlayerState"]["oil"] == 4

    def told_after(msg, **fields):
        a.backlog.clear()
        a.request(msg, **fields)
        for m in a.backlog:
            parts[m["msg"]] = m
        return [m["msg"] for m in a.backlog]

    slot = next(i for i, d in enumerate(parts["ShopState"]["offers"]) if d is not None)
    assert told_after("BuyHero", slot=slot) == ["PlayerState", "ShopState"]
    assert parts["ShopState"]["offers"][slot] is None
    uid = parts["PlayerState"]["bench"][0]["uid"]
    assert told_after("MoveHero", uid=uid, col=3, row=1) == ["PlayerState"]
    assert parts["PlayerState"]["board"] == [{"uid": uid, "def": parts["PlayerState"]["board"][0]["def"], "star": 1, "col": 3, "row": 1}]
    assert told_after("MoveHero", uid=uid, col=3, row=1) == []
    assert told_after("LockShop", on=True) == ["ShopState"]
    assert told_after("LockShop", on=True) == []
    assert told_after("SellHero", uid=uid) == ["PlayerState"]
    a.fails("no_such_unit", "SellHero", uid=uid)
    a.fails("not_enough_oil", "UpgradeLevel") if parts["PlayerState"]["oil"] < 4 else told_after("UpgradeLevel")
    assert told_after("StateRequest") == ["MatchState", "PlayerState", "ShopState"]
    a.fails("unknown_message", "Dance")


def hostile(c):
    """Bad tickets, bad logins, malformed and oversized input, floods, impostors."""
    server = c.server("a1")
    x = Conn(server.ports["clients"])
    x.fails("bad_ticket", "JoinMatch", ticket="0" * 32)
    assert x.recv() is None
    x = Conn(c.port)
    x.fails("login_first", "MatchmakingRequest", region="alpha")
    x.fails("bad_token", "LoginRequest", token="0" * 32)
    x.fails("bad_name", "LoginRequest", name="<script>")
    x.fails("missing_msg", 7)
    x.sock.sendall(b"[1,2\n[]\n")
    x.expect("Error", code="bad_json")
    x.expect("Error", code="bad_json")
    x.sock.sendall(b"x" * 8192)
    x.expect("Error", code="line_too_long")
    impostor = Conn(c.node_port)
    impostor.send(op="register", secret="wrong-secret-0123456789", node="a1", region="alpha",
                  host="203.0.113.1", port=1, capacity=1)
    assert impostor.recv() is None
    flood = login(c.port, "Flood")
    flood.sock.sendall(b'{"msg":"Ping"}\n' * 200)
    replies = []
    while (m := flood.recv()) is not None:  # a reset here would mean a lost message
        replies.append(m)
    assert replies[-1].get("code") == "rate_limited" and 70 <= len(replies) < 200, len(replies)
    login(c.port, "Ann").request("Ping")  # everyone else is unaffected

    # Someone holds connections without ever saying who they are, to take everyone's place.
    for port in (c.port, server.ports["clients"]):
        silent = [socket.create_connection(("127.0.0.1", port), source_address=("127.0.0.9", 0)) for _ in range(130)]
        time.sleep(0.3)
        def hung_up(sock):
            sock.setblocking(False)
            try:
                return sock.recv(1) == b""
            except BlockingIOError:
                return False
            except ConnectionResetError:
                return True
        assert sum(map(hung_up, silent)) == 30, "100 strangers per address"
        if port == c.port:
            login(port, "Bea").request("Ping")
        for sock in silent:
            sock.close()
    wait_until(lambda: hasattr(Conn(c.port, source="127.0.0.9").request("LoginRequest", name="Cat"), "get"), "room again")
    assert c.coordinator.p.poll() is None and server.p.poll() is None


def encryption(c):
    """With a certificate, everything between players and servers is encrypted, and nobody can pose as a server."""
    trust = c.use_tls()
    plain = Conn(c.port)
    plain.send(msg="LoginRequest", id=1, name="Ann")
    plain.expect("Error", code="encryption_required")
    assert plain.recv() is None
    try:
        Conn(c.port, tls=ssl.create_default_context())
        raise AssertionError("nobody has signed this certificate")
    except ssl.SSLCertVerificationError:
        pass
    ann, ben, cat = (login(c.port, n, tls=trust) for n in ("Ann", "Ben", "Cat"))
    assert ann.sock.version() == "TLSv1.3"

    # Match servers check the coordinator, too. This one trusts someone else.
    other, _ = make_certificate(c.tmp, "other")
    lost = Process(MATCHSERVER, node="lost", region="alpha", port=0, coordinator_port=c.node_port, coordinator_host="localhost",
                   coordinator_tls="on", coordinator_ca=other)
    wait_until(lambda: any("certificate verify failed" in line for line in lost.log), "it says why")
    assert ann.request("RegionsRequest")["regions"] == []
    lost.kill()
    c.server("a1", coordinator_host="localhost", coordinator_tls="on", coordinator_ca=c.certificate)
    c.server("b1", region="beta")  # on a private network, this one does without
    wait_region(ann, "alpha")
    wait_region(ann, "beta")

    for region in ("alpha", "beta"):
        ann.request("CreateLobby", region=region)
        ben.request("JoinLobby", code=ann.get("lobby")["code"])
        ann.request("StartLobby")
        found = [ann.wait_match(), ben.wait_match()]
        assert len(found[0]["fingerprint"]) == 64
        plain = Conn(found[0]["port"])
        plain.send(msg="JoinMatch", id=1, ticket=found[0]["ticket"])
        plain.expect("Error", code="encryption_required")
        seats = [join(m) for m in found]
        watcher = cat.request("SpectateRequest", account=ann.me["account"])
        assert watcher["fingerprint"] == found[0]["fingerprint"]
        assert join(watcher).expect("SpectatorState")
        play_all(seats)
        for p in (ann, ben):
            p.expect("MatchRewards")

    # While players still have an older game that does not encrypt: both.
    c.coordinator.kill()
    c.options.update(allow_plain="on")
    c.restart_coordinator()
    old, new = login(c.port, token=ann.me["token"]), login(c.port, token=ben.me["token"], tls=trust)
    wait_region(old)
    old.request("CreateLobby", region="alpha")
    new.request("JoinLobby", code=old.get("lobby")["code"])
    old.request("StartLobby")
    found = old.wait_match()
    seats = [Conn(found["port"]), join(new.wait_match())]
    seats[0].request("JoinMatch", ticket=found["ticket"])
    play_all(seats)


def operators(c):
    """Operators find, ban and rename players, announce maintenance, stop matches and servers. Only with their own key."""
    c.coordinator.kill()
    c.options.update(monitor_port=0, monitor_files="")
    c.env = {"WICKFALL_MONITOR_KEY": Web.KEY, "WICKFALL_ADMIN_KEY": "operators-only-0123456789"}
    c.restart_coordinator()
    web = Web(c.coordinator.ports["monitor"])

    def act(do, status=200, key=c.env["WICKFALL_ADMIN_KEY"], **order):
        code, _, body = web.get("/api/act", key=key, method="POST", body=json.dumps({"do": do, "by": "Olga", **order}))
        assert code == status, (do, code, body)
        return body
    def desk():
        return web.get("/api/status", key=c.env["WICKFALL_ADMIN_KEY"])[2]["desk"]

    one, two = c.server("a1"), c.server("a2", region="beta")
    ann, ben, cat, dan = c.players("Ann", "Ben", "Cat", "Dan")
    wait_region(ann, "beta")
    number = {p: p.me["account"] for p in (ann, ben, cat, dan)}

    # Who may do what.
    act("ban", 403, key=Web.KEY, account=number[ben], hours=0, reason="x")
    act("ban", 401, key="x" * 20, account=number[ben], hours=0, reason="x")
    assert "desk" not in web.status() and "Ann" not in json.dumps(web.status())
    assert web.get("/api/act", key=c.env["WICKFALL_ADMIN_KEY"])[0] == 405
    for body in ("", "[]", "{", "x" * 9000):
        try:
            assert web.get("/api/act", key=c.env["WICKFALL_ADMIN_KEY"], method="POST", body=body)[0] in (400, 413)
        except (http.client.HTTPException, ConnectionError):
            assert len(body) > 8192
    act("dance", 400)
    act("ban", 400, account=999, hours=1, reason="x")
    act("ban", 400, account=number[ben], hours=1, reason="")
    act("ban", 400, account=number[ben], reason="how long?")
    act("notice", 400, by="", text="who says so?")
    act("notice", 400, by="Olga\nroot", text="who says so?")
    act("rename", 400, account=number[ben], name="<b>")
    act("cancel_match", 400, match="nothing")
    act("drain", 400, server="nothing")
    act("unban", 400, account=number[ben])
    assert desk()["actions"] == [], "nothing has happened"

    # Reports, from two matches.
    def start(region, *players):
        players[0].request("CreateLobby", region=region)
        for p in players[1:]:
            p.request("JoinLobby", code=players[0].get("lobby")["code"])
        players[0].request("StartLobby")
        return [p.wait_match() for p in players]
    found = start("alpha", ann, ben, cat)
    match = found[0]["match"]
    ann.request("ReportPlayer", account=number[ben], match=match, reason="cheating", text="sees my shop")
    cat.request("ReportPlayer", account=number[ben], match=match, reason="cheating")
    cat.request("ReportPlayer", account=number[ann], match=match, reason="name")
    dan.fails("not_a_member", "ReportPlayer", account=number[ben], match=match, reason="cheating")
    ann.fails("bad_request", "ReportPlayer", account=number[ben], match=match, reason="winning")
    ann.fails("bad_request", "ReportPlayer", account=number[ann], match=match, reason="name")
    suspects = desk()["suspects"]
    assert [(x["account"], x["reporters"]) for x in suspects] == [(number[ben], 2), (number[ann], 1)]
    assert suspects[0]["match"] == match and {r_["text"] for r_ in suspects[0]["list"]} == {"sees my shop", ""}
    act("settle", account=number[ann])
    assert [x["account"] for x in desk()["suspects"]] == [number[ben]]

    # A ban, in the middle of a match.
    seats = [join(m) for m in found]
    seats[1].expect("MatchState")
    dan.request("CreateParty")
    act("ban", account=number[ben], hours=48, reason="Reads other people's shops")
    for conn in (ben, seats[1]):
        conn.expect("Error", code="banned")
        while (m := conn.recv()) is not None:
            assert m["msg"] != "PlayerState"
    Conn(found[1]["port"]).fails("bad_ticket", "JoinMatch", ticket=found[1]["ticket"])
    refused = Conn(c.port).fails("banned", "LoginRequest", token=ben.me["token"])
    assert refused["reason"] == "Reads other people's shops" and abs(refused["until"] - time.time() - 48 * 3600) < 10
    assert desk()["suspects"] == [] and [b["account"] for b in desk()["banned"]] == [number[ben]]
    who = act("find", text="be")["players"]
    assert len(who) == 1 and who[0]["ban"]["reason"] == refused["reason"] and not who[0]["online"]
    play_all([seats[0], seats[2]])
    for p in (ann, cat):
        p.expect("MatchRewards")

    # Names, for everyone who sees them.
    ann.request("JoinParty", code=dan.get("party")["code"])
    act("rename", account=number[ann], name="Player 1")
    ann.wait("profile", lambda p: p["name"] == "Player 1")
    dan.wait("party", lambda p: [m["name"] for m in p["members"]] == ["Dan", "Player 1"])

    # Maintenance outlasts a restart of the coordinator, and so does everything else.
    act("notice", text="New heroes at 18:00")
    dan.expect("ServiceNotice", text="New heroes at 18:00", maintenance_in_s=None)
    running = start("beta", cat)[0]
    seat = join(running)
    dan.request("MatchmakingRequest", region="beta")
    act("maintenance", on=True, in_minutes=0)
    dan.wait("queue", lambda q: q is None)
    dan.fails("maintenance", "MatchmakingRequest", region="beta")
    assert any("Maintenance" in p["text"] for p in web.status()["problems"])
    c.coordinator.kill()
    c.restart_coordinator()
    web = Web(c.coordinator.ports["monitor"])
    Conn(c.port).fails("banned", "LoginRequest", token=ben.me["token"])
    dan = login(c.port, token=dan.me["token"])
    dan.expect("ServiceNotice", text="New heroes at 18:00", maintenance_in_s=0)
    wait_region(dan, "beta")
    dan.fails("maintenance", "MatchmakingRequest", region="beta")
    dan.request("CreateLobby", region="beta")
    dan.fails("maintenance", "StartLobby")
    dan.request("LeaveLobby")
    play_all([seat])  # it was never disturbed
    act("maintenance", on=False)
    act("notice", text="")
    act("unban", account=number[ben])
    ben = login(c.port, token=ben.me["token"])
    ben.request("Ping")
    assert not any(m["msg"] == "ServiceNotice" for m in ben.backlog)

    # Old games.
    act("min_build", build=12)
    Conn(c.port).fails("update_required", "LoginRequest", name="Eve")
    Conn(c.port).fails("update_required", "LoginRequest", name="Eve", build=11)
    Conn(c.port).request("LoginRequest", name="Eve", build=12)

    # A match that has to go, and a server.
    wait_region(dan)
    stuck = join(start("alpha", dan)[0])
    act("cancel_match", match=dan.get("match")["match"])
    dan.expect("MatchCancelled", reason="stopped_by_operator")
    stuck.expect("MatchCancelled")
    dan.wait("lobby", lambda x: x is None)
    last = join(start("beta", dan)[0])
    act("drain", server="a2")
    wait_region(dan, "beta", False)
    assert two.p.poll() is None
    play_all([last])
    dan.expect("MatchRewards")
    assert two.p.wait(15) == 0 and one.p.poll() is None

    said = [a["what"] for a in desk()["actions"]]
    assert said[0] == "told a2 to finish its matches and stop" and said[-1].startswith("settled the reports about Ann") and len(said) == 11, said
    assert all(a["by"] == "Olga" for a in desk()["actions"])
    assert any("operator Olga: stopped match" in e["text"] for e in web.status()["events"])

    # The same numbers for machines.
    code, headers, body = web.get("/metrics")
    assert code == 200 and "0.0.4" in headers["Content-Type"] and web.get("/metrics", key=None)[0] == 401
    values = {}
    for line in body.decode().splitlines():
        if line.startswith("#"):
            assert line.split()[1] in ("HELP", "TYPE"), line
            continue
        name, value = line.rsplit(" ", 1)
        assert name not in values, name
        values[name] = float(value)
    assert values['wickfall_server_up{server="a1",region="alpha"}'] == 1 and values["wickfall_players_online"] == 2
    assert values['wickfall_matches_cancelled_total{reason="stopped_by_operator"}'] == 1 and values["wickfall_maintenance"] == 0
    assert values["wickfall_backup_timestamp_seconds"] > time.time() - 100
    assert web.get("/healthz", key=None)[0] == 200


def backups(c):
    """Every few hours a copy is made, and one is enough to go on after the original is lost."""
    folder = os.path.join(c.tmp, "backups")
    def copied():
        return os.path.isdir(folder) and len([n for n in os.listdir(folder) if n.endswith(".jsonl")]) == 2
    wait_until(copied, "the first copies")
    ann = login(c.port, "Ann")
    c.coordinator.kill()
    for name in os.listdir(folder):
        os.remove(os.path.join(folder, name))
    c.restart_coordinator()
    wait_until(copied, "a copy of both files")
    copies = {n.split("-")[0]: os.path.join(folder, n) for n in os.listdir(folder)}
    assert set(copies) == {"profiles", "moderation"} and os.stat(copies["profiles"]).st_mode & 0o077 == 0
    ben = login(c.port, "Ben")
    c.coordinator.kill()

    lines = open(c.data).read().splitlines()
    open(c.data, "w").write("\n".join([lines[0][:20], *lines]) + "\n")  # damaged in the middle: better to stop than to guess
    broken = subprocess.run([COORDINATOR, "--port", "0", "--node-port", "0", "--data", c.data, "--moderation", "", "--backups", "", "--replays", ""],
                            env=ENV, capture_output=True, text=True, timeout=10)
    assert broken.returncode == 1 and "corrupt" in broken.stderr, broken
    os.replace(copies["profiles"], c.data)
    c.restart_coordinator()
    assert login(c.port, token=ann.me["token"]).get("profile")["name"] == "Ann"
    Conn(c.port).fails("bad_token", "LoginRequest", token=ben.me["token"])  # he came after the copy


class FakeSteam:
    """Stands in for partner.steam-api.com, over real TLS with its own certificate."""

    KEY, APP = "FAKEKEY0123456789", 480

    def __init__(self, tmp):
        self.certificate, key = make_certificate(tmp, "steam")
        self.accounts = {}  # ticket -> params of the answer
        self.received = []  # tickets, in order of arrival
        self.status = 200
        self.gate = threading.Event()  # answers wait for this
        self.gate.set()
        steam = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                url = urlparse(self.path)
                q = {k: v[0] for k, v in parse_qs(url.query).items()}
                steam.received.append(q.get("ticket"))
                steam.gate.wait(20)
                good = (url.path == "/ISteamUserAuth/AuthenticateUserTicket/v1/" and q.get("key") == steam.KEY
                        and q.get("appid") == str(steam.APP) and q.get("identity") == "wickfall")
                status = steam.status if good else 403
                known = steam.accounts.get(q.get("ticket"))
                body = json.dumps({"response": {"params": known} if known else
                                   {"error": {"errorcode": 101, "errordesc": "Invalid ticket"}}}).encode()
                self.send_response(status)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        self.http = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.http.handle_error = lambda *args: None  # refused handshakes are part of the test
        self.port = self.http.server_address[1]
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(self.certificate, key)
        self.http.socket = tls.wrap_socket(self.http.socket, server_side=True, do_handshake_on_connect=False)
        threading.Thread(target=self.http.serve_forever, daemon=True).start()

    def ticket(self, steam_id, **extra):
        ticket = os.urandom(234).hex()
        self.accounts[ticket] = {"result": "OK", "steamid": str(steam_id), "ownersteamid": str(steam_id),
                                 "vacbanned": False, "publisherbanned": False, **extra}
        return ticket


def steam_login(c, ticket, name="Someone"):
    x = Conn(c.port)
    x.me = x.request("LoginRequest", steam_ticket=ticket, name=name)
    return x


def steam(c):
    """Steam decides who gets in, slowness there holds up nobody else, and our key stays private."""
    fake = FakeSteam(c.tmp)
    c.use_steam(fake)
    ann = steam_login(c, fake.ticket(76561190000000001), "Ann \u2603 of  the <b>North</b> and Beyond")
    assert ann.me["name"] == "Ann  of  the bNorthb" and "token" not in ann.me, ann.me
    again = steam_login(c, fake.ticket(76561190000000001), "Renamed")  # a new ticket, the same person
    assert again.me["account"] == ann.me["account"]
    ann.expect("Error", code="logged_in_elsewhere")
    assert steam_login(c, fake.ticket(76561190000000002)).me["account"] != ann.me["account"]

    x = Conn(c.port)
    x.fails("steam_ticket_required", "LoginRequest", name="Ann")  # development logins are off
    x.fails("steam_ticket_required", "LoginRequest", token="0" * 32)
    x.fails("steam_ticket_required", "LoginRequest", steam_ticket="abc&key=1")
    x.fails("steam_ticket_rejected", "LoginRequest", steam_ticket="ab" * 2560)  # the longest one possible
    x.fails("banned", "LoginRequest", steam_ticket=fake.ticket(3, publisherbanned=True))
    assert x.recv() is None, "should be cut off after five failures"
    fake.status = 503
    Conn(c.port).fails("auth_unavailable", "LoginRequest", steam_ticket=fake.ticket(4))
    fake.status = 200

    fake.gate.clear()
    slow = Conn(c.port)
    slow.send(msg="LoginRequest", id=1, steam_ticket=fake.ticket(5), name="Slow")
    slow.last_id = 1
    slow.fails("login_pending", "LoginRequest", steam_ticket=fake.ticket(5))
    gone, abandoned = Conn(c.port), fake.ticket(6)
    gone.send(msg="LoginRequest", steam_ticket=abandoned)
    gone.close()
    wait_until(lambda: abandoned in fake.received, "the abandoned login reaches Steam")
    start = time.time()
    again.request("Ping")
    assert time.time() - start < 1, "other players had to wait for Steam"
    fake.gate.set()
    slow.expect("Ok", id=1, name="Slow")

    # Never talk to an impostor: wrong name on the certificate, or one nobody vouches for.
    for host, trusted in (("127.0.0.1", True), ("localhost", False)):
        c.coordinator.kill()
        c.options["steam_host"] = host
        c.env = {"WICKFALL_STEAM_KEY": fake.KEY, **({"SSL_CERT_FILE": fake.certificate} if trusted else {})}
        c.restart_coordinator()
        secret = fake.ticket(7)
        Conn(c.port).fails("auth_unavailable", "LoginRequest", steam_ticket=secret)
        wait_until(lambda: any("certificate verify failed" in line for line in c.coordinator.log), "refusal in the log")
        time.sleep(0.2)
        assert secret not in fake.received, "our key was sent to an impostor"
    for p in processes:
        assert fake.KEY not in "".join(p.log), "the key ended up in a log"
    assert fake.KEY not in open(c.data).read()


def workflow(c):
    """The whole path of a ranked match, in order, for eight Steam players."""
    fake = FakeSteam(c.tmp)
    c.use_steam(fake, queue_wait_ms=30000)  # so the match can only come from eight people, not from waiting
    c.server("a1", "alpha"), c.server("b1", "beta")

    # 1-2. Steam says who they are, and the coordinator lets them in.
    everyone = [steam_login(c, fake.ticket(100 + i), f"P{i}") for i in range(8)]
    me = everyone[0]
    wait_region(me, "beta")
    trace = []
    normal_recv = me.recv

    def traced():
        m = normal_recv()
        if m and m["msg"] in ("SharedObjectChanged", "SharedObjectRemoved") and m["type"] != "profile":
            data = m.get("data", {})
            trace.append((m["type"], data.get("state", "waiting") if m["msg"] == "SharedObjectChanged" else "gone"))
        elif m and m["msg"] in ("MatchFound", "ServerConnectionInfo", "MatchRewards"):
            trace.append(m["msg"])
        return m
    me.recv = traced

    # 3-7. Queue, group, lobby, regional server, connection details.
    for p in everyone:
        p.request("MatchmakingRequest", region="beta")
    found = [p.wait_match() for p in everyone]
    assert len({m["match"] for m in found}) == 1 and all(m["region"] == "beta" for m in found)
    assert len({m["ticket"] for m in found}) == 8
    room = me.get("lobby")
    assert room["matchmade"] and [m["account"] for m in room["members"]] == [p.me["account"] for p in everyone]
    me.fails("in_match", "LeaveLobby")

    # 8-9. The match server plays it out and reports.
    results = play_all([join(m) for m in found])
    place = {s["account"]: s["place"] for s in results[0]["standings"]}

    # 10. Rating, rewards and progression.
    changes = {}
    for p in everyone:
        over = p.expect("MatchRewards", place=place[p.me["account"]])
        profile = p.get("profile")
        assert profile["rating"] == 1000 + over["delta"] and profile["games"] == 1
        assert profile["wax"] == over["rewards"]["wax"]
        assert (profile["level"] == 2) == (over["place"] == 1) == (over["rewards"]["levels_gained"] == 1)
        changes[over["place"]] = (over["delta"], over["rewards"]["xp"])
    assert [changes[i] for i in range(1, 9)] == sorted(changes.values(), reverse=True)
    assert trace == [("queue", "waiting"), ("queue", "gone"), ("lobby", "starting"), "MatchFound",
                     ("lobby", "playing"), "ServerConnectionInfo", ("lobby", "gone"), ("last_match", "waiting"),
                     "MatchRewards"], trace


def unity_client_service(c):
    """The Unity package copes with everything operators do, and trusts only the right server."""
    c.env = {"WICKFALL_ADMIN_KEY": "operators-only-0123456789"}
    c.use_tls(monitor_port=0, monitor_files="")
    c.server("a1", prep_ms=20000)
    done = subprocess.run(["dotnet", os.environ["WICKFALL_CLIENT_TEST"], "service", str(c.port), "alpha", str(c.coordinator.ports["monitor"]),
                           c.env["WICKFALL_ADMIN_KEY"]], env={**os.environ, "WICKFALL_FINGERPRINT": c.fingerprint()},
                          capture_output=True, text=True, timeout=55)
    assert done.returncode == 0, done.stdout + done.stderr
    print(done.stdout.strip())


def unity_client(c):
    """The Unity package's own code plays a match, including dropped links and battle replays. Everything is encrypted."""
    c.use_tls()
    c.server("a1", playback_percent=2, combat_init_ms=10, settlement_ms=10)
    done = subprocess.run(["dotnet", os.environ["WICKFALL_CLIENT_TEST"], str(c.port), "alpha"],
                          env={**os.environ, "WICKFALL_FINGERPRINT": c.fingerprint()}, capture_output=True, text=True, timeout=55)
    assert done.returncode == 0, done.stdout + done.stderr
    print(done.stdout.strip())
    fake = FakeSteam(c.tmp)
    c.use_steam(fake)
    done = subprocess.run(["dotnet", os.environ["WICKFALL_CLIENT_TEST"], str(c.port), "alpha", fake.ticket(9)],
                          env={**os.environ, "WICKFALL_FINGERPRINT": c.fingerprint()}, capture_output=True, text=True, timeout=30)
    assert done.returncode == 0, done.stdout + done.stderr
    print(done.stdout.strip())


class BadNetwork:
    """Stands between client and servers, on 127.0.0.2, and behaves like a mobile network on a bad day,
    about eight times faster than a real one."""
    DELAY, JITTER, BYTES_PER_SECOND = 0.02, 0.03, 150_000

    def __init__(self, seed):
        self.random = random.Random(seed)
        self.links = []
        self.stalled_until = 0  # nothing gets through, but nothing is lost
        self.dead_until = 0  # no service: whatever is sent is lost, and so is every link
        self.events = collections.Counter()
        self.over = False

    def forward(self, port):
        listener = socket.create_server(("127.0.0.2", port))
        def accept():
            while True:
                client, _ = listener.accept()
                link = {"dead": time.time() < self.dead_until, "ends": [client, socket.create_connection(("127.0.0.1", port))]}
                self.links.append(link)
                for a, b in (link["ends"], link["ends"][::-1]):
                    queue_ = queue.Queue()
                    threading.Thread(target=self.receive, args=(link, a, queue_), daemon=True).start()
                    threading.Thread(target=self.deliver, args=(link, b, queue_), daemon=True).start()
        threading.Thread(target=accept, daemon=True).start()

    def receive(self, link, end, out):
        free_at = 0
        while True:
            try:
                data = end.recv(1400)
            except OSError:
                data = b""
            now = time.time()
            free_at = max(free_at, now) + len(data) / self.BYTES_PER_SECOND
            out.put((free_at + self.DELAY + self.random.random() * self.JITTER, data))
            if not data:
                return

    def deliver(self, link, end, source):
        while True:
            at, data = source.get()
            while (wait := max(at, self.stalled_until) - time.time()) > 0:
                time.sleep(wait)
            if link["dead"]:
                continue  # swallowed, not even a hang-up gets through
            try:
                if data:
                    end.sendall(data)
                else:
                    end.shutdown(socket.SHUT_WR)
                    return
            except OSError:
                return

    def misbehave(self):
        while not self.over:
            time.sleep(0.3 + self.random.random() * 1.7)
            event = self.random.choice(("stall", "stall", "cut", "reset", "blackout"))
            self.events[event] += 1
            if event == "stall":
                self.stalled_until = time.time() + 0.2 + self.random.random() * 0.8
            if event == "blackout":
                self.dead_until = time.time() + 0.5 + self.random.random() * 2
            for link in [k for k in self.links if not k["dead"]]:
                if event == "cut" and self.random.random() < 0.6 or event == "blackout":
                    link["dead"] = True
                if event == "reset":
                    link["dead"] = True
                    for end in link["ends"]:
                        end.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                        end.close()


def unity_client_3g(c):
    """The Unity package plays through a network that keeps failing in every way a mobile network does."""
    seed = int(os.environ.get("WICKFALL_SEED", 0)) or random.randrange(1, 10**6)
    network = BadNetwork(seed)
    c.options.update(session_grace_ms=11000, queue_grace_ms=1900)
    trust, env = None, dict(os.environ)
    if seed % 2:  # with and without encryption
        trust, env = c.use_tls(), {**env, "WICKFALL_FINGERPRINT": c.fingerprint()}
    else:
        c.coordinator.kill()
        c.restart_coordinator()
    server = c.server("a1", public_host="127.0.0.2", prep_ms=2500, combat_init_ms=250, settlement_ms=300, playback_percent=8)
    wait_region(login(c.port, "Zed", tls=trust))
    network.forward(c.port)
    network.forward(server.ports["clients"])
    threading.Thread(target=network.misbehave, daemon=True).start()
    done = subprocess.run(["dotnet", os.environ["WICKFALL_CLIENT_TEST"], "network", "127.0.0.2", str(c.port), "alpha"], env=env,
                          capture_output=True, text=True, timeout=100)
    network.over = True
    print(f"seed {seed}, {'encrypted' if seed % 2 else 'plain'}: {dict(network.events)}")
    assert done.returncode == 0, done.stdout + done.stderr
    print(done.stdout.strip())


SCENARIOS = {f.__name__: f for f in (lobby, party, session, items, monitor, replays, encryption, operators, backups, weak_signal, same_name, recovery, server_loss, drain, many_matches, spectators, battle_streaming, reconnect,
                                       state_updates, hostile,
                                       steam, workflow)}
if "WICKFALL_CLIENT_TEST" in os.environ:  # path to ClientTest.dll; needs .NET
    SCENARIOS.update(unity_client=unity_client, unity_client_3g=unity_client_3g, unity_client_service=unity_client_service)

for scenario in sys.argv[3:] or SCENARIOS:
    with tempfile.TemporaryDirectory() as tmp_dir:
        try:
            SCENARIOS[scenario](Cluster(tmp_dir))
            print("ok", scenario)
        except BaseException:
            for proc in processes:
                print(f"--- {proc.p.args}", *proc.log[-20:], sep="\n", file=sys.stderr)
            raise
        finally:
            for proc in processes:
                if proc.p.poll() is None:
                    proc.kill()
            for proc in processes:
                text = "".join(proc.log)
                assert "Sanitizer" not in text and "runtime error" not in text, text
            processes.clear()
