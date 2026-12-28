#!/bin/bash
# D16 golden 链对比：Mac 基线（test/scenario/golden）vs Windows 产出（$1）
# 输出：MATCH/DIFF 计数 + 每个差异场景的首个失配行（行号+两侧时点名）
# 依赖：python3（提取逻辑用 Python，bash 的 diff 格式解析不可靠——2026-10-25 教训）
set -euo pipefail
WIN_DIR="${1:?usage: compare_golden.sh <wuying_chains_dir>}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
MAC_DIR="$(cd "$SCRIPT_DIR/../../test/scenario/golden" && pwd)"

python3 - "$MAC_DIR" "$WIN_DIR" <<'PYEOF'
import glob, os, sys

mac_dir, win_dir = sys.argv[1], sys.argv[2]
match = diff_n = miss_win = miss_mac = 0
report = []
for mpath in sorted(glob.glob(os.path.join(mac_dir, '*.chain'))):
    name = os.path.basename(mpath)
    wpath = os.path.join(win_dir, name)
    if not os.path.exists(wpath):
        miss_win += 1
        continue
    mac = open(mpath, encoding='utf-8').read().splitlines()
    win = open(wpath, encoding='utf-8').read().splitlines()
    if mac == win:
        match += 1
        continue
    diff_n += 1
    n = min(len(mac), len(win))
    found = None
    for i in range(n):
        if mac[i] != win[i]:
            ph_m = mac[i].split(' ', 1)[1] if ' ' in mac[i] else mac[i][:40]
            ph_w = win[i].split(' ', 1)[1] if ' ' in win[i] else win[i][:40]
            found = (i + 1, ph_m, ph_w)
            break
    if not found:
        found = (min(len(mac), len(win)) + 1, f'<len mac={len(mac)} win={len(win)}>', '<length>')
    report.append((name, *found))
for wpath in sorted(glob.glob(os.path.join(win_dir, '*.chain'))):
    if not os.path.exists(os.path.join(mac_dir, os.path.basename(wpath))):
        miss_mac += 1

print(f'MATCH={match} DIFF={diff_n} MISSING_ON_WIN={miss_win} MISSING_ON_MAC={miss_mac}')
for name, ln, ph_m, ph_w in report:
    tag = '' if ph_m == ph_w else f'  [phase分歧: win={ph_w[:40]}]'
    print(f'{name[:-6]:44s} line{ln:4d}  {ph_m[:56]}{tag}')
PYEOF
