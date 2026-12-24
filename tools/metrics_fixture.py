#!/usr/bin/env python3
"""Writes a synthetic /api/metrics response (1 hour, 10 s step) for front-end work without a server.
Usage: tools/metrics_fixture.py [out.json]"""
import json, math, random, sys, time

out = sys.argv[1] if len(sys.argv) > 1 else "metrics_fixture.json"
random.seed(7)
now = int(time.time())
step = 10
n = 360
t = [now - (n - 1 - i) * step for i in range(n)]
S = {}
def series(f): return [f(i) for i in range(n)]
def noise(a): return random.uniform(-a, a)
S["cpu_user"]   = series(lambda i: max(0, 18 + 8 * math.sin(i / 25) + noise(6) + (25 if 300 < i < 330 else 0)))
S["cpu_system"] = series(lambda i: max(0, 5 + noise(2)))
S["cpu_iowait"] = series(lambda i: max(0, 1.5 + noise(1.5)))
S["cpu_irq"]    = series(lambda i: max(0, 0.8 + noise(0.5)))
S["cpu_other"]  = series(lambda i: max(0, 0.5 + noise(0.4)))
S["cpu_idle"]   = [max(0, 100 - S["cpu_user"][i] - S["cpu_system"][i] - S["cpu_iowait"][i] - S["cpu_irq"][i] - S["cpu_other"][i]) for i in range(n)]
S["cpu_busy"]   = [100 - v for v in S["cpu_idle"]]
S["load1"]  = series(lambda i: max(0.05, 1.1 + 0.4 * math.sin(i / 30) + noise(0.3)))
S["load5"]  = series(lambda i: max(0.05, 1.05 + 0.3 * math.sin(i / 40)))
S["load15"] = series(lambda i: 1.0 + 0.1 * math.sin(i / 60))
GiB = 1024 ** 3
S["mem_total"] = [23 * GiB] * n
S["mem_cache"] = series(lambda i: 14.2 * GiB + noise(0.1 * GiB))
S["mem_used"]  = series(lambda i: 7.5 * GiB + 0.4 * GiB * math.sin(i / 50) + noise(0.1 * GiB))
S["mem_free"]  = [S["mem_total"][i] - S["mem_cache"][i] - S["mem_used"][i] for i in range(n)]
S["swap_total"] = [8 * GiB] * n
S["swap_used"]  = series(lambda i: 3.4 * GiB + noise(0.02 * GiB))
S["psi_cpu"] = series(lambda i: max(0, 1.2 + noise(1)))
S["psi_mem"] = [0.0] * n
S["psi_io"]  = series(lambda i: max(0, 11 + noise(5)))
S["fs_used_pct./"]     = series(lambda i: 22.2 + i * 0.0005)
S["fs_used_pct./boot"] = [31.0] * n
S["fs_used_pct./home"] = series(lambda i: 64.0 + i * 0.001)
for iface, base in (("enp3s0", 900e3), ("docker0", 120e3), ("veth2245975", 40e3)):
    S["net_rx." + iface] = series(lambda i, b=base: max(0, b + b * 0.4 * math.sin(i / 17) + noise(b * 0.3) + (1.6e6 if iface == "enp3s0" and 200 < i < 203 else 0)))
    S["net_tx." + iface] = series(lambda i, b=base: max(0, b * 0.6 + noise(b * 0.2)))
S["proc_cpu"] = series(lambda i: max(0, 9 + 3 * math.sin(i / 20) + noise(2)))
S["proc_rss"] = series(lambda i: 190e6 + i * 2e3)
S["proc_threads"] = [27] * n
S["proc_fds"] = series(lambda i: 5230 + int(noise(40)))
S["conn_current"] = series(lambda i: 5000 + int(60 * math.sin(i / 15)))
S["msg_in_rate"]  = series(lambda i: 98000 + noise(4000))
S["msg_out_rate"] = series(lambda i: 125000 + noise(6000))
S["bytes_in_rate"]  = series(lambda i: 40e6 + noise(3e6))
S["bytes_out_rate"] = series(lambda i: 260e6 + noise(20e6))
S["players_online"]   = series(lambda i: 5000 + int(60 * math.sin(i / 15)))
S["players_lobby"]    = series(lambda i: 180 + int(noise(40)))
S["players_matching"] = series(lambda i: 60 + int(noise(30)))
S["players_in_battle"] = [S["players_online"][i] - S["players_lobby"][i] - S["players_matching"][i] for i in range(n)]
S["players_dc_in_battle"] = series(lambda i: 12 + int(noise(8)))
S["rooms_active"] = series(lambda i: 1240 + int(noise(20)))
S["battles_started_rate"]  = series(lambda i: 95 + noise(20))
S["battles_finished_rate"] = series(lambda i: 94 + noise(20))
S["logins_rate"] = series(lambda i: 120 + noise(60))
S["logins_failed_rate"] = series(lambda i: max(0, 2 + noise(2)))
S["reconnects_rate"] = series(lambda i: 38 + noise(25))
S["reconnects_failed_rate"] = series(lambda i: max(0, 0.5 + noise(0.5)))
S["tick_avg_us"] = series(lambda i: 9 + noise(3))
S["tick_max_us"] = series(lambda i: 1200 + noise(200))
S["rtt_avg_ms"] = series(lambda i: 136 + 6 * math.sin(i / 12) + noise(4))
S["rtt_max_ms"] = series(lambda i: 290 + noise(40))
S["db_pending"] = series(lambda i: max(0, int(3 + noise(3))))
S["db_queries_rate"] = series(lambda i: 42 + noise(10))
S["db_errors_rate"] = [0.0] * n
S["mesh_peers"] = [4] * n
S["mesh_in_rate"]  = series(lambda i: 61000 + noise(3000))
S["mesh_out_rate"] = series(lambda i: 17000 + noise(1500))
S["pool_queued"] = series(lambda i: max(0, int(noise(3))))
S["protocol_errors_rate"] = [0.0] * n
S["tls_handshake_rate"] = series(lambda i: 110 + noise(50))
S["registry_sessions"] = S["players_online"]
S["queue_2"] = series(lambda i: int(abs(noise(6)))); S["queue_4"] = series(lambda i: int(abs(noise(12)))); S["queue_8"] = series(lambda i: int(abs(noise(20))))
# a gap: the node was restarted around i=120..126
for k in S:
    for i in range(120, 127): S[k][i] = None
latest = {k: v[-1] for k, v in S.items()}
doc = {
    "node": "lobby", "role": "lobby", "hostname": "csbiweb", "os": "Linux 6.8.0-149-generic", "version": "1.0.0",
    "now": now, "sampleSec": 5, "step": step, "retentionSec": 86400,
    "t": t, "series": S, "latest": latest,
    "host": {"cores": 4, "memTotal": 23 * GiB, "swapTotal": 8 * GiB, "uptimeSec": 7 * 7 * 86400, "loadAvailable": True, "psiAvailable": True,
             "rootFsMount": "/", "rootFsTotal": 913 * GiB},
    "fs": [{"mount": "/", "device": "/dev/md2", "fstype": "ext4", "total": 913 * GiB, "used": int(913 * GiB * 0.222)},
           {"mount": "/boot", "device": "/dev/md0", "fstype": "ext4", "total": GiB, "used": int(0.31 * GiB)},
           {"mount": "/home", "device": "/dev/md3", "fstype": "ext4", "total": 1800 * GiB, "used": int(1800 * GiB * 0.64)}],
    "net": ["enp3s0", "docker0", "veth2245975"],
}
json.dump(doc, open(out, "w"))
print(f"wrote {out}: {n} points, {len(S)} series")
