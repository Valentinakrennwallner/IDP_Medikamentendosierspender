#!/usr/bin/env python3
"""Turn a cppcheck XML report into a CSV sorted by severity.

Usage: cppcheck_summary.py <cppcheck.xml> <findings.csv>
Prints a count per severity. Only sorts - the team rates the findings.
"""
import csv
import sys
import xml.etree.ElementTree as ET
from collections import Counter

ORDER = ["error", "warning", "portability", "performance", "style", "information"]


def main():
    root = ET.parse(sys.argv[1]).getroot()
    rows = []
    for err in root.iter("error"):
        loc = err.find("location")
        rows.append({
            "severity": err.get("severity", ""),
            "id": err.get("id", ""),
            "cwe": err.get("cwe", ""),
            "file": loc.get("file", "") if loc is not None else "",
            "line": loc.get("line", "") if loc is not None else "",
            "message": err.get("msg", ""),
        })
    rank = {s: i for i, s in enumerate(ORDER)}
    rows.sort(key=lambda r: (rank.get(r["severity"], len(ORDER)), r["file"], int(r["line"] or 0)))

    with open(sys.argv[2], "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["severity", "id", "cwe", "file", "line", "message"])
        writer.writeheader()
        writer.writerows(rows)

    counts = Counter(r["severity"] for r in rows)
    print("cppcheck findings: " + ", ".join(f"{s}={counts[s]}" for s in ORDER if counts[s]) or "none")


if __name__ == "__main__":
    main()
