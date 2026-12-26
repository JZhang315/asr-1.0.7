"""How many matches can one match server carry? Real processes and connections.

Usage: load.py <build directory> [matches] [speed] [encrypted] [match server options ...]
Time runs `speed` times faster than in a real game, so N matches weigh as much as
N * speed real ones. Server and clients get separate cores so they do not compete.
"""
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

build = os.path.abspath(sys.argv[1])
matches = int(sys.argv[2]) if len(sys.argv) > 2 else 200
speed = float(sys.argv[3]) if len(sys.argv) > 3 else 20
encrypted = sys.argv[4:5] == ["encrypted"]
server_options = sys.argv[5 if encrypted else 4:]
cores = os.cpu_count()
server_cores = max(1, cores // 4)
ENV = {**os.environ, "WICKFALL_NODE_SECRET": "load-secret-0123456789"}


def start(core_list, *args):
    p = subprocess.Popen(["taskset", "-c", core_list, *args], env=ENV, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True)
    started.append(p)
    return p, dict(re.findall(r"(\w+)=(\d+)", p.stdout.readline()))


def cpu_seconds(pid):
    """Per thread, so that a saturated one stands out."""
    out = []
    for tid in os.listdir(f"/proc/{pid}/task"):
        fields = open(f"/proc/{pid}/task/{tid}/stat").read().rsplit(")", 1)[1].split()
        out.append((int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK"))
    return out


started = []


def main(tmp):
    prep = int(30000 / speed)
    tls = []
    if encrypted:
        subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "2",
                        "-subj", "/CN=localhost", "-keyout", tmp + "/tls.key", "-out", tmp + "/tls.pem"], check=True, capture_output=True)
        tls = ["--tls-cert", tmp + "/tls.pem", "--tls-key", tmp + "/tls.key"]
    co, ports = start(str(server_cores), build + "/wickfall_coordinator", "--port", "0", "--node-port", "0",
                      "--data", tmp + "/p.jsonl", "--replays", tmp + "/replays", "--moderation", "", "--backups", "",
                      "--max-unknown-per-address", "100000", *tls)
    ms, _ = start(f"0-{server_cores - 1}", build + "/wickfall_matchserver", "--port", "0", "--coordinator-port", ports["nodes"],
                  "--region", "load", "--capacity", str(matches), "--workers", str(max(1, server_cores - 1)),
                  "--prep-ms", str(prep), "--combat-init-ms", str(int(2000 / speed)),
                  "--settlement-ms", str(int(4000 / speed)), "--playback-percent", str(int(100 / speed)),
                  "--join-ms", "60000", "--max-unknown-per-address", "100000", *server_options)
    time.sleep(1.5)
    samples = []
    stop = threading.Event()

    def sample():
        while not stop.wait(1):
            samples.append((time.time(), cpu_seconds(ms.pid)))
    threading.Thread(target=sample, daemon=True).start()
    began = time.time()
    done = subprocess.run(["taskset", "-c", f"{server_cores + 1}-{cores - 1}", build + "/wickfall_load",
                           ports["clients"], "load", str(matches), str(prep), *(["encrypted"] if encrypted else [])], capture_output=True, text=True)
    took = time.time() - began
    stop.set()
    memory = int(re.search(r"VmHWM:\s+(\d+)", open(f"/proc/{ms.pid}/status").read())[1]) // 1024
    total = sum(cpu_seconds(ms.pid))

    # The busiest stretch of ten seconds, by thread: the first is the network thread.
    peak = max(([(b - a) / (samples[i + 10][0] - samples[i][0]) for a, b in zip(samples[i][1], samples[i + 10][1])]
                for i in range(len(samples) - 10)), key=sum, default=[0, 0])
    print(done.stdout.strip() or done.stderr.strip())
    print(f"{matches} matches at {speed:g}x speed in {took:.0f} s; peak memory {memory} MB")
    print(f"match server CPU: {total / matches * 1000:.1f} ms per match; at the busiest, network thread "
          f"{peak[0]:.0%}, workers {sum(peak[1:]):.0%} of {len(peak) - 1} cores")
    sys.exit(done.returncode)


with tempfile.TemporaryDirectory() as tmp_dir:
    try:
        main(tmp_dir)
    finally:
        for process in started:
            process.kill()
