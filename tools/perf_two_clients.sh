#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build/release}"
SERVER="$BUILD_DIR/deadblizz_server"
CLIENT="$BUILD_DIR/deadblizz"
LOG_DIR="$ROOT/perf-logs"
PORT="${PORT:-7777}"
mkdir -p "$LOG_DIR"
if [[ ! -x "$SERVER" || ! -x "$CLIENT" ]]; then
  echo "Build executables not found in $BUILD_DIR (pass build directory as first argument)." >&2
  exit 1
fi
"$SERVER" --scene "$ROOT/assets/scenes/test.dbscene" --port "$PORT" \
  >"$LOG_DIR/server.log" 2>&1 &
SERVER_PID=$!
cleanup() {
  kill "$SERVER_PID" 2>/dev/null || true
  wait "$SERVER_PID" 2>/dev/null || true
}
trap cleanup EXIT INT TERM
sleep 1
"$CLIENT" --connect "127.0.0.1:$PORT" --name Perf-A --present-mode immediate \
  >"$LOG_DIR/client-a.log" 2>&1 &
CLIENT_A_PID=$!
"$CLIENT" --connect "127.0.0.1:$PORT" --name Perf-B --present-mode immediate \
  >"$LOG_DIR/client-b.log" 2>&1 &
CLIENT_B_PID=$!
cleanup_clients() {
  kill "$CLIENT_A_PID" "$CLIENT_B_PID" 2>/dev/null || true
  wait "$CLIENT_A_PID" "$CLIENT_B_PID" 2>/dev/null || true
}
trap 'cleanup_clients; cleanup' EXIT INT TERM
printf 'Started server and two clients. Logs: %s\nClose both client windows or press Ctrl+C to stop.' "$LOG_DIR"
wait "$CLIENT_A_PID" "$CLIENT_B_PID"
