#!/usr/bin/env bash
# Rebuild from public inputs in a fresh checkout. Never use a developer's database.
set -euo pipefail
export LC_ALL=C
export PYTHONUTF8=1
cd "$(dirname -- "${BASH_SOURCE[0]}")/../.."

if [[ $# != 1 || ! $1 =~ ^[0-9a-f]{40}$ ]]; then
    printf 'Usage: bash tools/ci/build_public_db.sh <full-mirror-sha>\n' >&2
    exit 2
fi
if [[ -e scripts/data || -L scripts/data ]]; then
    printf 'Refusing to rebuild over existing scripts/data; use a fresh checkout.\n' >&2
    exit 1
fi
command -v sqlite3 >/dev/null
python=${PYTHON:-python3}
db=scripts/data/processed/seer_unity.sqlite

stage() {
    local label=$1 started=$SECONDS
    shift
    "$@"
    printf 'Public DB %s: %ss\n' "$label" "$((SECONDS - started))"
}

printf 'Public mirror revision: %s\n' "$1"
stage fetch "$python" -I scripts/fetch_seer_unity_bytes.py --mirror-sha "$1"
stage decode "$python" -I scripts/decode_seer_bytes.py --strict
stage import "$python" -I scripts/import_seer_unity_sqlite.py --public-only
stage patches bash tools/db_patches/apply_all.sh "$db"

integrity=$(sqlite3 -readonly "$db" 'PRAGMA quick_check;')
data_check=$(sqlite3 -readonly "$db" 'SELECT (SELECT count(*) FROM moves)>0 AND (SELECT count(*) FROM monsters)>0 AND (SELECT count(*) FROM battle_items)=0;')
# Native sqlite3.exe may print CRLF; Bash command substitution leaves the CR.
[[ ${integrity%$'\r'} == ok && ${data_check%$'\r'} == 1 ]]
printf 'Public DB verified: mirror data present, no battle-item snapshot, total %ss\n' "$SECONDS"
