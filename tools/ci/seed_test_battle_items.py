#!/usr/bin/env python3
"""Seed only the synthetic battle-item behavior asserted by public scenarios."""
import argparse
import sqlite3
from contextlib import closing
from pathlib import Path

# IDs and effects asserted by scenarios 025, 115, 5660, 6150 and 8911.
# Names and unused columns are not taken from any game snapshot.
ITEMS = (
    (300011, "CI HP restore", 20, None, None, None, None),
    (300016, "CI PP restore", None, 5, None, None, None),
    (300614, "CI burn cure", None, None, 2, None, None),
    (300701, "CI HP and PP restore", 150, 3, None, None, None),
    (300749, "CI HP and status cure", 170, None, None, 1, None),
    (300750, "CI PP and stat reset", None, 5, None, None, 1),
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path, help="Fresh public test database with no battle-item rows")
    database = parser.parse_args().database
    if database.is_symlink() or not database.is_file():
        parser.error("expected an existing regular test database, not a link")
    uri = database.resolve().as_uri() + "?mode=rw"
    with closing(sqlite3.connect(uri, uri=True)) as conn, conn:
        conn.execute("BEGIN IMMEDIATE")
        if conn.execute("SELECT 1 FROM battle_items LIMIT 1").fetchone():
            parser.error("battle_items must be empty; refusing to modify an existing fixture or snapshot")
        conn.executemany(
            """INSERT INTO battle_items
               (item_id, name, hp, pp, remove_mon_stat, remove_all_mon_stat, remove_bt_lv_down)
               VALUES (?, ?, ?, ?, ?, ?, ?)""",
            ITEMS,
        )
    print(f"Seeded {len(ITEMS)} synthetic test items (no snapshot)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
