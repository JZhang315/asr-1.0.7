#!/usr/bin/env bash
# Starts a local multi-node cluster for testing:
#   lobby     clients :7779 (direct, dev)  dashboard :8080  mesh :7800
#   battle-1  mesh :7801  dashboard :8082
#   battle-2  mesh :7802  dashboard :8083
#   gateway-1 clients :7777 dashboard :8084
#   gateway-2 clients :7778 dashboard :8085
# Usage: tools/run_cluster.sh start [extra --key=value args for every node]
#        tools/run_cluster.sh stop
#        tools/run_cluster.sh status
#        tools/run_cluster.sh restart <node> [extra args]   # one node only (e.g. a lobby deploy);
#                                                            # extra args default to the ones given at start
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${ARENA_BIN:-$ROOT/build/linux-release/bin/gameserver}"
RUN="${ARENA_RUN_DIR:-$ROOT/build/cluster}"
CONF="$ROOT/config/server.conf"
NODES=(lobby battle-1 battle-2 gateway-1 gateway-2)
mkdir -p "$RUN/logs" "$RUN/data"

node_args() {   # name -> role arguments
  case "$1" in
    lobby)     echo --node_role=lobby   --listen_port=7779 --dashboard_port=8080 --mesh_listen_port=7800 --data_dir="$RUN/data" ;;
    battle-1)  echo --node_role=battle  --dashboard_port=8082 --mesh_listen_port=7801 --mesh_advertise=127.0.0.1:7801 --lobby_mesh_addr=127.0.0.1:7800 ;;
    battle-2)  echo --node_role=battle  --dashboard_port=8083 --mesh_listen_port=7802 --mesh_advertise=127.0.0.1:7802 --lobby_mesh_addr=127.0.0.1:7800 ;;
    gateway-1) echo --node_role=gateway --listen_port=7777 --dashboard_port=8084 --mesh_listen_port=0 --lobby_mesh_addr=127.0.0.1:7800 ;;
    gateway-2) echo --node_role=gateway --listen_port=7778 --dashboard_port=8085 --mesh_listen_port=0 --lobby_mesh_addr=127.0.0.1:7800 ;;
    *) echo "unknown node '$1' (${NODES[*]})" >&2; return 1 ;;
  esac
}

# The server's pid: the pid file if that process is alive, else the process whose
# command line *starts* with the binary and carries this node id (never a shell
# that merely mentions it).
node_pid() {
  local name="$1" pid=""
  [ -f "$RUN/$name.pid" ] && pid=$(cat "$RUN/$name.pid")
  if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then echo "$pid"; return 0; fi
  pgrep -f -- "^$BIN .*--node_id=$name( |$)" | head -1 || true
}

start_node() {   # name, extra args...
  local name="$1"; shift
  # Fully detached: own session, all stdio redirected, no inherited pipe, so
  # `tools/run_cluster.sh start | tee log` returns as soon as the nodes are up.
  # shellcheck disable=SC2046
  ( cd "$ROOT/build/linux-release/bin" && exec setsid nohup "$BIN" --config="$CONF" --node_id="$name" --log_level=info \
      --log_file="$RUN/logs/$name.log" $(node_args "$name") "$@" >> "$RUN/logs/$name.out" 2>&1 < /dev/null ) &
  disown "$!" 2>/dev/null || true
  local pid=""
  for _ in $(seq 1 20); do
    pid=$(pgrep -f -- "^$BIN .*--node_id=$name( |$)" | head -1 || true)
    [ -n "$pid" ] && break; sleep 0.1
  done
  [ -n "$pid" ] || { echo "failed to start $name (see $RUN/logs/$name.out)" >&2; return 1; }
  echo "$pid" > "$RUN/$name.pid"
  echo "started $name (pid $pid)"
}

stop_nodes() {   # names...
  local pids=() name pid
  for name in "$@"; do
    pid=$(node_pid "$name")
    rm -f "$RUN/$name.pid"
    [ -n "$pid" ] || continue
    if kill -INT "$pid" 2>/dev/null; then echo "stopping $name ($pid)"; pids+=("$pid"); fi
  done
  # wait for a clean exit (sockets must be released before a restart), then force
  for _ in $(seq 1 40); do
    local alive=0
    for pid in "${pids[@]:-}"; do [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null && alive=1; done
    [ "$alive" = 0 ] && break; sleep 0.25
  done
  for pid in "${pids[@]:-}"; do [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null && { echo "force killing $pid"; kill -9 "$pid"; }; done
  return 0   # the loop above ends false once the last process is gone; do not trip set -e
}

case "${1:-start}" in
  start)
    shift || true
    printf '%s\n' "$@" > "$RUN/extra.args"
    for n in "${NODES[@]}"; do start_node "$n" "$@"; done
    sleep 1.5
    for p in 8080 8082 8083 8084 8085; do printf '  dashboard :%s -> %s\n' "$p" "$(curl -s -m 2 http://127.0.0.1:$p/healthz || echo DOWN)"; done
    ;;
  stop)
    stop_nodes "${NODES[@]}"
    ;;
  restart)
    name="${2:?usage: $0 restart <node> [extra args]}"; shift 2 || true
    node_args "$name" > /dev/null
    if [ $# -eq 0 ] && [ -s "$RUN/extra.args" ]; then mapfile -t EXTRA < "$RUN/extra.args"; else EXTRA=("$@"); fi
    stop_nodes "$name"
    start_node "$name" "${EXTRA[@]}"
    ;;
  status)
    for n in "${NODES[@]}"; do
      pid=$(node_pid "$n")
      if [ -n "$pid" ]; then echo "$n running ($pid)"; else echo "$n NOT running"; fi
    done
    curl -s -m 2 http://127.0.0.1:8080/api/nodes | python3 -m json.tool 2>/dev/null | head -60 || true
    ;;
  *) echo "usage: $0 start [args]|stop|status|restart <node> [args]"; exit 2 ;;
esac
