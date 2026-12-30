#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

. "$ROOT/scripts/toolchain.sh"
if [ ! -x "$BLOOD" ]; then
  echo "test.sh: missing compiler ($BLOOD). Run ./scripts/bootstrap.sh first." >&2
  exit 1
fi
ensure_std_store

# The native UI tests invoke clang by name, including when LLVM isn't on the Windows PATH.
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*)
    if ! command -v clang >/dev/null 2>&1 && [ -x "/c/Program Files/LLVM/bin/clang.exe" ]; then
      export PATH="/c/Program Files/LLVM/bin:$PATH"
    fi
    ;;
esac

DB="${BLOOD_DB:-$ROOT/.blood/store}"

START_MS="$(($(date +%s) * 1000))"
log_run() {
  local rc="$1"
  local end_ms elapsed kind
  end_ms="$(($(date +%s) * 1000))"
  elapsed=$((end_ms - START_MS))
  if [ "$rc" -ne 0 ]; then
    kind="refusal"
  elif [ "$elapsed" -ge 5000 ]; then
    kind="slow"
  else
    kind="run"
  fi
  "$ROOT/scripts/blood-feedback.sh" log "$kind" "$elapsed" "test.sh (exit=$rc)" >/dev/null 2>&1 || true
}
trap 'rc=$?; log_run "$rc"' EXIT
if [ "$#" -gt 0 ]; then
  "$BLOOD" --db "$DB" --format=tty test "$@"
else
  # Every test file the workspace owns: the app's and the shared ui toolkit's.
  TESTS=()
  while IFS= read -r f; do
    TESTS+=("$f")
  done < <(find src -name '*_tests.blood' -type f | sort)
  TESTS+=(libs/ui{,_*}/*_tests.blood libs/plugin{,-*}/*_tests.blood)
  "$BLOOD" --db "$DB" --format=tty test "${TESTS[@]}"
fi
