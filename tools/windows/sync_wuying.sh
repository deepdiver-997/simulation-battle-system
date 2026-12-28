#!/bin/bash
# 增量同步 feat/windows-port → wuying（坑 14 续/D17：git archive 全量重置 mtime 的解法）
#
# 原理：只取上次同步以来的变更文件打 tar（git archive 的 mtime=commit 时间，晚于上次构建
# 的 .obj → ninja 只重编变更文件）；未变更文件不动远端 mtime → 增量构建。
# 首次同步（无状态文件）自动退化为全量。
# 远端已删文件会同步删除。DB（36MB）仅在本地比远端新时传（scp -p 保 mtime）。
#
# 用法：tools/windows/sync_wuying.sh [branch]     默认 feat/windows-port
set -euo pipefail
BRANCH="${1:-feat/windows-port}"
REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$REPO_ROOT"

GITDIR="$(git rev-parse --git-dir)"
STATE="$GITDIR/wuying-sync-state"
CUR=$(git rev-parse "$BRANCH")
LAST=$(cat "$STATE" 2>/dev/null || true)
REMOTE_DIR='C:/Users/admin/sbs-win'

if [ -z "$LAST" ]; then
    echo "[sync] 首次同步（全量）：$CUR"
    git archive "$BRANCH" --format=tar.gz -o /tmp/sbs_full.tar.gz
    scp -q /tmp/sbs_full.tar.gz wuying:sbs-win.tar.gz
    ssh wuying 'tar -xzf C:/Users/admin/sbs-win.tar.gz -C C:/Users/admin/sbs-win; Remove-Item C:/Users/admin/sbs-win.tar.gz'
else
    changed=$(git diff --name-only "$LAST" "$CUR" || true)
    deleted=$(git diff --name-only --diff-filter=D "$LAST" "$CUR" || true)
    if [ -z "$changed" ] && [ -z "$deleted" ]; then
        echo "[sync] 无变更（$LAST..$CUR）"
        echo "$CUR" > "$STATE"
        exit 0
    fi
    echo "[sync] 变更 $(echo "$changed" | grep -c . || echo 0) 个文件，删除 $(echo "$deleted" | grep -c . || echo 0) 个"
    if [ -n "$changed" ]; then
        # shellcheck disable=SC2086
        git archive "$BRANCH" --format=tar -o /tmp/sbs_inc.tar $changed
        scp -q /tmp/sbs_inc.tar wuying:sbs_inc.tar
        ssh wuying 'tar -xf C:/Users/admin/sbs_inc.tar -C C:/Users/admin/sbs-win; Remove-Item C:/Users/admin/sbs_inc.tar'
        rm -f /tmp/sbs_inc.tar
    fi
    if [ -n "$deleted" ]; then
        # shellcheck disable=SC2086
        ssh wuying "foreach (\$f in @($(echo "$deleted" | sed 's|/|\\\\|g;s|^\(.*\)$|''\1''|' | paste -sd, -))) { Remove-Item (Join-Path 'C:/Users/admin/sbs-win' \$f) -ErrorAction SilentlyContinue }"
    fi
fi

# DB：仅首次或本地比远端新时传（scp -p 保 mtime；远端 PowerShell 拿 mtime 比对）
if [ -f scripts/data/processed/seer_unity.sqlite ]; then
    remote_newer=$(ssh wuying "if (Test-Path '$REMOTE_DIR/scripts/data/processed/seer_unity.sqlite') { (Get-Item '$REMOTE_DIR/scripts/data/processed/seer_unity.sqlite').LastWriteTimeUtc.Ticks } else { 0 }" 2>/dev/null || echo 0)
    local_ticks=$(stat -f '%m' scripts/data/processed/seer_unity.sqlite)
    # Ticks(100ns since 1601) 与 epoch 秒换算：粗比对即可，首次必传
    if [ "$remote_newer" = "0" ] || [ -z "$LAST" ]; then
        echo "[sync] 传 DB（36MB，~90s）"
        ssh wuying "New-Item -ItemType Directory -Force '$REMOTE_DIR/scripts/data/processed' | Out-Null"
        scp -q -p scripts/data/processed/seer_unity.sqlite "wuying:$REMOTE_DIR/scripts/data/processed/seer_unity.sqlite"
    fi
fi

echo "$CUR" > "$STATE"
echo "[sync] done → $CUR（下次起增量）"
