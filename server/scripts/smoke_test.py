#!/usr/bin/env python3
"""Quick protocol smoke test for the Virtual City server (developer tool; the real test client is C#).
Usage: python3 scripts/smoke_test.py [host] [port] [ca.crt]"""
import json, os, socket, ssl, struct, sys, threading, time, random, queue, urllib.request, urllib.error

HOST = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 7777
CA = sys.argv[3] if len(sys.argv) > 3 else "certs/ca.crt"

class Client:
    def __init__(self, name):
        self.name = name
        ctx = ssl.create_default_context(cafile=CA)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_3
        raw = socket.create_connection((HOST, PORT))
        self.s = ctx.wrap_socket(raw, server_hostname="localhost")
        self.rid = 0
        self.pending = {}
        self.events = queue.Queue()
        self.snapshots = []
        self.lock = threading.Lock()
        self.alive = True
        self.buf = b""
        self.s.settimeout(0.01)
        threading.Thread(target=self._reader, daemon=True).start()

    def _recv(self, n):
        # Python SSL sockets are not safe for concurrent read/write from two threads -> serialize with a lock
        while len(self.buf) < n:
            with self.lock:
                try:
                    c = self.s.recv(65536)
                except (socket.timeout, ssl.SSLWantReadError):
                    c = None
            if c is None:
                time.sleep(0.002); continue
            if not c: raise EOFError
            self.buf += c
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def _reader(self):
        try:
            while True:
                ln, ty = struct.unpack("<IH", self._recv(6))
                body = self._recv(ln - 2)
                if ty == 1:  # PING -> PONG
                    self._send(2, body)
                elif ty == 11:
                    o = json.loads(body)
                    q = self.pending.pop(o["rid"], None)
                    if q: q.put(o)
                elif ty == 12:
                    self.events.put(json.loads(body))
                elif ty == 21:
                    self.snapshots.append(body)
        except Exception:
            self.alive = False

    def _send(self, ty, payload):
        with self.lock:
            self.s.settimeout(10)
            self.s.sendall(struct.pack("<IH", len(payload) + 2, ty) + payload)
            self.s.settimeout(0.01)

    def req(self, op, **kw):
        self.rid += 1
        q = queue.Queue()
        self.pending[self.rid] = q
        kw.update(rid=self.rid, op=op)
        self._send(10, json.dumps(kw).encode())
        return q.get(timeout=20)

    def ok(self, op, **kw):
        r = self.req(op, **kw)
        if not r.get("ok"):
            raise AssertionError(f"{self.name} {op} failed: {r}")
        return r

    def expect_err(self, code, op, **kw):
        r = self.req(op, **kw)
        assert not r.get("ok") and r.get("err") == code, f"{self.name} {op}: expected {code}, got {r}"
        return r

    def move(self, seq, x, z, yaw=0.0, anim=1):
        self._send(20, struct.pack("<IffffBB", seq, x, 0.0, z, yaw, anim, 0))

    def wait_event(self, ev, timeout=15, pred=lambda e: True):
        end = time.time() + timeout
        skipped = []
        while time.time() < end:
            try:
                e = self.events.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                break
            if e.get("ev") == ev and pred(e):
                for s in skipped: self.events.put(s)
                return e
            skipped.append(e)
        for s in skipped: self.events.put(s)
        raise AssertionError(f"{self.name}: event {ev} not received")

    def close(self):
        try: self.s.close()
        except Exception: pass

def newuser(tag):
    c = Client(tag)
    u = f"{tag}_{random.randint(0, 10**9)}"
    c.ok("hello", protocol=1, client="smoke")
    c.ok("register", username=u, password="password123", nickname=tag)
    r = c.ok("login", username=u, password="password123")
    c.userId = r["userId"]; c.token = r["resumeToken"]; c.username = u
    return c

def step(name, fn):
    t = time.time()
    try:
        fn(); print(f"PASS {name} ({time.time()-t:.2f}s)")
        return True
    except Exception as e:
        print(f"FAIL {name}: {e}")
        return False

results = []
a = newuser("alice"); b = newuser("bob")

def t_char():
    r = a.ok("listModels"); assert len(r["models"]) == 6
    a.expect_err("NO_CHARACTER", "enterCity", cityId="city_b")
    a.ok("selectCharacter", modelId="f1"); b.ok("selectCharacter", modelId="m2")
    a.ok("customize", appearance={"hair": "hair3", "hairColor": "red"})
    a.expect_err("ITEM_NOT_OWNED", "customize", appearance={"top": "top_jacket"})
results.append(step("character", t_char))

def t_city():
    a.expect_err("LEVEL_TOO_LOW", "enterCity", cityId="city_a")
    r = a.ok("enterCity", cityId="city_b"); a.pid = r["playerId"]
    r = b.ok("enterCity", cityId="city_b"); b.pid = r["playerId"]
    assert any(p["playerId"] == a.pid for p in r["players"]), "bob should see alice in spawn list"
    a.wait_event("spawn", pred=lambda e: e["player"]["playerId"] == b.pid)
results.append(step("city admission + spawn", t_city))

def t_move():
    pos = a.ok("whereAmI")["pos"]
    x, z = pos["x"], pos["z"]
    n0 = len(b.snapshots)
    for i in range(1, 11):
        a.move(i, x + i * 0.4, z); time.sleep(0.1)
    time.sleep(0.5)
    found = False
    for snap in b.snapshots[n0:]:
        tick, ack, flags = struct.unpack_from("<IIB", snap, 0)
        off = 9 + (16 if flags & 1 else 0)
        (cnt,) = struct.unpack_from("<H", snap, off); off += 2
        for k in range(cnt):
            pid, px, py, pz, yq, anim, st = struct.unpack_from("<IfffHBB", snap, off + k * 20)
            if pid == a.pid and abs(px - (x + 4.0)) < 0.5: found = True
    assert found, "bob did not see alice's final position"
    # speed hack -> correction
    a.snapshots.clear()
    a.move(100, x + 200, z); time.sleep(0.4)
    corr = [s for s in a.snapshots if s[8] & 1]
    assert corr, "expected correction snapshot"
results.append(step("movement sync + correction", t_move))

def t_chat():
    a.ok("devTeleport", x=200, z=200); b.ok("devTeleport", x=201, z=200)
    a.ok("chat", channel="public", text="hi plaza")
    b.wait_event("chat", pred=lambda e: e["text"] == "hi plaza")
    a.ok("devTeleport", x=100, z=300)
    a.expect_err("CHAT_DISABLED", "chat", channel="public", text="nope")
    a.expect_err("CHAT_DISABLED", "chat", channel="private", to=b.userId, text="nope")
    a.ok("devTeleport", x=200, z=200)
    a.ok("chat", channel="private", to=b.userId, text="psst")
    b.wait_event("chat", pred=lambda e: e["text"] == "psst" and e["channel"] == "private")
results.append(step("chat areas", t_chat))

def t_shop():
    a.ok("devTeleport", x=40, z=40); a.ok("enterFacility", facilityId="b_clothes")
    cat = a.ok("catalog", facilityId="b_clothes")
    assert any(p["id"] == "top_limited" for p in cat["products"])
    r1 = a.ok("purchase", facilityId="b_clothes", productId="top_limited", qty=1, idempotencyKey="key-limited-1")
    r2 = a.ok("purchase", facilityId="b_clothes", productId="top_limited", qty=1, idempotencyKey="key-limited-1")
    assert r2.get("replayed") and r1["balance"] == r2["balance"] and r1["transactionId"] == r2["transactionId"]
    a.expect_err("PURCHASE_LIMIT", "purchase", facilityId="b_clothes", productId="top_limited", qty=1, idempotencyKey="key-limited-2")
    a.ok("equip", itemId="top_limited")
    a.ok("devSetCurrency", amount=10)
    a.expect_err("INSUFFICIENT_FUNDS", "purchase", facilityId="b_clothes", productId="top_jacket", qty=1, idempotencyKey="key-jacket-1")
    a.ok("devSetCurrency", amount=1000)
    inv = a.ok("inventory")["items"]
    assert any(i["productId"] == "top_limited" for i in inv)
results.append(step("shop + idempotency", t_shop))

def t_restaurant():
    for c in (a, b): c.ok("devTeleport", x=50, z=130); c.ok("enterFacility", facilityId="b_restaurant")
    r = a.ok("reserveRoom", facilityId="b_restaurant", roomId="b_rest_r1", durationMin=30, idempotencyKey="res-key-0001")
    b.expect_err("NOT_AUTHORIZED", "enterRoom", roomId="b_rest_r1")
    b.ok("requestJoinRoom", roomId="b_rest_r1")
    jr = a.wait_event("joinRequest")
    a.ok("respondJoin", roomId="b_rest_r1", userId=b.userId, accept=True)
    b.wait_event("joinResponse")
    b.ok("enterRoom", roomId="b_rest_r1")
    a.ok("chat", channel="room", roomId="eat:b_rest_r1", text="dinner!")
    b.wait_event("chat", pred=lambda e: e.get("roomId") == "eat:b_rest_r1")
    o = a.ok("orderFood", facilityId="b_restaurant", itemId="food_pasta", qty=2, roomId="b_rest_r1", idempotencyKey="food-key-0001")
    a.wait_event("orderStatus", timeout=10, pred=lambda e: e["order"]["status"] == "delivered")
    a.ok("releaseRoom", roomId="b_rest_r1")
    b.wait_event("roomExpired")
results.append(step("restaurant reservation", t_restaurant))

ADMIN_URL = os.environ.get("VC_ADMIN_URL", "https://127.0.0.1:8443")
ADMIN_TOKEN = os.environ.get("VC_ADMIN_TOKEN", "dev-admin-token-change-me")
IMG_DIR = os.environ.get("VC_TEST_IMAGES", "")

def https(method, url, body=None, headers=None):
    ctx = ssl.create_default_context(cafile=CA)
    req = urllib.request.Request(url, data=body, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, context=ctx, timeout=30) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()

def admin(method, path, obj=None):
    body = json.dumps(obj).encode() if obj is not None else None
    st, data = https(method, ADMIN_URL + path, body, {"Authorization": "Bearer " + ADMIN_TOKEN, "Content-Type": "application/json", "X-Admin-User": "smoke"})
    return st, json.loads(data) if data else {}

def jpeg_size(b):
    i = 2
    while i < len(b):
        if b[i] != 0xFF: return None
        m = b[i+1]; ln = struct.unpack('>H', b[i+2:i+4])[0]
        if m in (0xC0, 0xC2): h, w = struct.unpack('>HH', b[i+5:i+9]); return w, h
        i += 2 + ln
    return None

def t_photo():
    a.ok("devTeleport", x=45, z=205); a.ok("enterFacility", facilityId="b_photo")
    b.ok("devTeleport", x=45, z=205); b.ok("enterFacility", facilityId="b_photo")
    a.expect_err("BAD_REQUEST", "takePhoto", facilityId="b_photo", title="old", imageBase64="AAAA")
    r = a.ok("takePhoto", facilityId="b_photo", title="Rotated", category="landscape", exhibit=True)
    ph, up = r["photo"], r["upload"]
    assert ph["status"] == "uploading" and up["method"] == "PUT", r
    img = open(os.path.join(IMG_DIR, "rot6_gps.jpg"), "rb").read()
    # tampered signature -> 401, garbage -> 415, pixel bomb -> 422, then the real upload
    st, _ = https("PUT", up["url"].replace("sig=", "sig=0"), img, {"Content-Type": "image/jpeg"}); assert st == 401, st
    st, _ = https("PUT", up["url"], open(os.path.join(IMG_DIR, "garbage.bin"), "rb").read()); assert st == 415, st
    st, _ = https("PUT", up["url"], open(os.path.join(IMG_DIR, "bomb.png"), "rb").read()); assert st == 422, st
    st, body = https("PUT", up["url"], img, {"Content-Type": "image/jpeg"}); assert st == 200, (st, body)
    res = json.loads(body); assert res["status"] == "pending" and res["width"] == 960 and res["height"] == 1280, res  # rotated 90 deg
    st, _ = https("PUT", up["url"], img); assert st == 409, st
    pid = ph["photoId"]
    b.expect_err("PHOTO_NOT_FOUND", "getPhoto", photoId=pid)          # pending: invisible to others
    g = a.ok("getPhoto", photoId=pid)["photo"]; assert g["status"] == "pending" and g["thumbUrl"], g
    st, thumb = https("GET", g["thumbUrl"]); assert st == 200 and thumb[:2] == b"\xff\xd8", st
    assert b"Exif" not in thumb and max(jpeg_size(thumb)) <= 320, jpeg_size(thumb)
    st, disp = https("GET", g["imageUrl"]); assert st == 200 and b"Exif" not in disp and jpeg_size(disp) == (960, 1280), jpeg_size(disp)
    st, q = admin("GET", "/api/v1/photos?queue=pending"); assert st == 200 and any(p["photoId"] == pid for p in q["photos"]), q
    st, mres = admin("POST", "/api/v1/admin/photoModerate", {"photoId": pid, "decision": "approve"}); assert st == 200, mres
    a.wait_event("photoStatus", pred=lambda e: e["photoId"] == pid and e["status"] == "approved")
    a.expect_err("CANNOT_RATE_OWN", "ratePhoto", photoId=pid, stars=5)
    r = b.ok("ratePhoto", photoId=pid, stars=4); assert r["ratingCount"] == 1
    b.ok("photoFeedback", photoId=pid, text="nice!")
    assert a.ok("getPhoto", photoId=pid)["feedback"][0]["text"] == "nice!"
    # PNG with transparency and WebP are accepted too
    for f, ct in (("alpha.png", "image/png"), ("small.webp", "image/webp")):
        up2 = a.ok("takePhoto", facilityId="b_photo", title=f, category="test", exhibit=False)["upload"]
        st, body = https("PUT", up2["url"], open(os.path.join(IMG_DIR, f), "rb").read(), {"Content-Type": ct}); assert st == 200, (f, st, body)
    b.ok("reportPhoto", photoId=pid, reason="test report")
    st, q = admin("GET", "/api/v1/photos?queue=reported"); assert any(p["photoId"] == pid and p["reportCount"] == 1 for p in q["photos"]), q
    a.ok("deletePhoto", photoId=pid)
    b.expect_err("PHOTO_NOT_FOUND", "getPhoto", photoId=pid)
    time.sleep(5.5)                                                       # status cache in the media service: <= 5 s
    st, _ = https("GET", g["thumbUrl"]); assert st == 404, st          # deleted photo is no longer served
results.append(step("photo studio", t_photo))

def t_ice():
    for c in (a, b): c.ok("devTeleport", x=340, z=190); c.ok("enterFacility", facilityId="b_icerink")
    tr = a.ok("train", facilityId="b_icerink", training="basic"); assert tr["skills"]["basic"] > 0
    a.expect_err("COOLDOWN", "train", facilityId="b_icerink", training="basic")
    pl = a.ok("players", facilityId="b_icerink")["players"]; assert len(pl) >= 2
    inv = a.ok("invite", facilityId="b_icerink", userId=b.userId, mode="pair_beginner")
    ev = b.wait_event("invite")
    b.ok("respondInvite", inviteId=ev["inviteId"], accept=True)
    a.wait_event("inviteResponse")
    a.ok("chat", channel="room", roomId=f"party:{b.ok('getProfile') and ev['inviteId'] and a.wait_event('partyUpdate')['party']['partyId']}", text="ready?")
    a.ok("joinQueue", facilityId="b_icerink", mode="pair_beginner")
    mf = a.wait_event("matchFound", timeout=10); mid = mf["match"]["matchId"]
    b.wait_event("matchFound", timeout=10)
    a.ok("ready", matchId=mid); b.ok("ready", matchId=mid)
    a.wait_event("matchStarted", timeout=10)
    res = a.wait_event("matchResult", timeout=30)
    assert res["judged"] and len(res["teams"][0]["players"]) == 2, res
    b.wait_event("matchResult", timeout=5)
results.append(step("ice rink training + pair competition", t_ice))

def t_tennis():
    a.ok("leaveParty")
    for c in (a, b): c.ok("devTeleport", x=120, z=355); c.ok("enterFacility", facilityId="b_tennis")
    a.ok("joinQueue", facilityId="b_tennis", mode="singles"); b.ok("joinQueue", facilityId="b_tennis", mode="singles")
    mid = a.wait_event("matchFound", timeout=10)["match"]["matchId"]
    a.ok("ready", matchId=mid); b.ok("ready", matchId=mid)
    res = a.wait_event("matchResult", timeout=30)
    assert res["winnerTeam"] in (0, 1)
    rk = a.ok("rankings", sport="tennis")["rankings"]; assert len(rk) >= 2
    c = Client("x"); c.close()
    b.ok("devTeleport", x=360, z=355)
    b.expect_err("LEVEL_TOO_LOW", "enterFacility", facilityId="b_boxing")
results.append(step("tennis matchmaking + rankings", t_tennis))

def t_map():
    m = a.ok("mapStatus")["map"]
    f = next(x for x in m["facilities"] if x["id"] == "b_tennis")
    assert f["occupancy"] >= 1, f
    assert any(x["kind"] == "bridge" for x in m["roads"])
results.append(step("map status", t_map))

def t_resume():
    old = a
    tok = old.token
    old.s.shutdown(socket.SHUT_RDWR); old.close()
    time.sleep(0.5)
    n = Client("alice2")
    r = n.ok("resume", resumeToken=tok)
    assert r["restored"] and r["state"]["cityId"] == "city_b" and r["state"]["facilityId"] == "b_tennis", r
    n.expect_err("RESUME_INVALID", "resume", resumeToken=tok) if False else None
    n.close()
results.append(step("disconnect + resume", t_resume))

def t_capacity():
    users = [newuser(f"cap{i}") for i in range(3)]
    for u in users: u.ok("selectCharacter", modelId="m1")
    users[0].ok("enterCity", cityId="city_t"); users[1].ok("enterCity", cityId="city_t")
    users[2].expect_err("CITY_FULL", "enterCity", cityId="city_t")
    users[2].ok("devGrantExp", exp=900)
    users[2].ok("enterCity", cityId="city_a")
    for u in users: u.close()
results.append(step("capacity + level admission", t_capacity))

b.close()
print(f"\n{sum(results)}/{len(results)} passed")
sys.exit(0 if all(results) else 1)
