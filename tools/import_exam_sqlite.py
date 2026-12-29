#!/usr/bin/env python3
"""Export HAM一点通 SQLite bank into HAM Toolbox compact UTF-8 records."""

from __future__ import annotations

import argparse
import sqlite3
from pathlib import Path


def clean(value: str | None) -> str:
    return " ".join((value or "").replace("\t", " ").splitlines()).strip()


def export(db_path: Path, output: Path) -> None:
    connection = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    connection.row_factory = sqlite3.Row
    meta = dict(connection.execute("SELECT key, value FROM meta"))
    print("bank:", meta)
    output.mkdir(parents=True, exist_ok=True)
    for category in ("A", "B", "C"):
        rows = connection.execute(
            """
            SELECT q.id, q.qno, q.stem, q.chapter_code, q.image_file,
                   GROUP_CONCAT(a.idx) AS answer_indices
            FROM q_category c
            JOIN question q ON q.id = c.question_id
            JOIN q_answer a ON a.question_id = q.id
            WHERE c.cat = ?
            GROUP BY q.id
            ORDER BY q.id
            """,
            (category,),
        ).fetchall()
        lines: list[str] = []
        for row in rows:
            options = []
            option_rows = connection.execute(
                "SELECT idx, text FROM q_option WHERE question_id = ? ORDER BY idx",
                (row["id"],),
            ).fetchall()
            for option in option_rows:
                options.append(clean(option["text"]))
            while len(options) < 4:
                options.append("")
            answer_set = {int(value) for value in row["answer_indices"].split(",")}
            answer = "".join(chr(ord("A") + index) for index in sorted(answer_set))
            prompt = clean(row["stem"])
            if row["image_file"]:
                prompt = f"[含官方附图] {prompt}"
            qno = clean(row["qno"])
            fields = [
                qno,
                clean(row["chapter_code"]),
                qno,
                prompt,
                answer,
                *options[:4],
            ]
            lines.append("\t".join(fields))
        target = output / f"exam_{category.lower()}.dat"
        target.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"class {category}: {len(lines)} questions -> {target}")
    connection.close()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("database", type=Path)
    parser.add_argument("--output", type=Path, default=Path("components/app_core/data"))
    args = parser.parse_args()
    export(args.database, args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
