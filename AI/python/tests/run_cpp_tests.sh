#!/bin/bash
# Runs the C++ AI router and model opponent tests (vcmitest, built with -DENABLE_TEST=ON) against the mock router.
# Usage: AI/python/tests/run_cpp_tests.sh [build dir, default build] [extra gtest args]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
BUILD="${1:-$REPO/build}"; shift || true
PORT_FILE="$(mktemp)"
python3 "$HERE/mock_router.py" --port 0 --port-file "$PORT_FILE" --key test-key --slow-seconds 3 > /dev/null 2>&1 &
MOCK=$!
trap 'kill $MOCK 2>/dev/null; rm -f "$PORT_FILE"' EXIT
for _ in $(seq 50); do [ -s "$PORT_FILE" ] && break; sleep 0.1; done
export VCMI_AI_MOCK_ROUTER_URL="$(cat "$PORT_FILE")" VCMI_AI_MOCK_ROUTER_KEY=test-key VCMI_AI_FAKE_CLAUDE="$HERE/fake_claude.py" VCMI_AI_FAKE_CODEX="$HERE/fake_codex.py"
cd "$BUILD/bin"
./vcmitest --gtest_filter='HttpClientTest.*:AiRouterTest.*:AiConfigTest.*:ModelAiTest.*:CliChatClientTest.*:DirectChatClientTest.*' "$@"
