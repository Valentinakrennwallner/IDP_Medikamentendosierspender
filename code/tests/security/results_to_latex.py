#!/usr/bin/env python3
"""Turn the security scan results into LaTeX snippets for the document.

Usage:
  results_to_latex.py <results dir> [<output dir>]

<results dir> is docs/security/results/<commit>/ (contains esp32/ and/or
raspberry-pi/, e.g. the unpacked artifacts of the GitHub workflow).
<output dir> defaults to docs/security/generated/.

Writes:
  facts.tex          macros: commit, dates, tool versions, counts
  esp_sbom_libs.tex  table rows: third-party libraries with own version
  esp_sbom_full.tex  table rows: all SBOM packages (appendix)
  esp_cves.tex       table rows: CVEs reported for the ESP32 (found/excluded)
  pi_sbom.tex        table rows: Ubuntu packages of the gateway
  pi_cves.tex        table rows: CVEs of the Ubuntu packages
  cppcheck.tex       table rows: cppcheck findings of both devices

Only formats; the assessment (Top 5) is written in the document.
"""
import csv
import json
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

SEVERITY_ORDER = ["error", "warning", "portability", "performance", "style", "information"]


def tex(text):
    """Escape text for LaTeX."""
    repl = {
        "\\": r"\textbackslash{}", "&": r"\&", "%": r"\%", "$": r"\$",
        "#": r"\#", "_": r"\_", "{": r"\{", "}": r"\}",
        "~": r"\textasciitilde{}", "^": r"\textasciicircum{}",
    }
    return "".join(repl.get(ch, ch) for ch in str(text))


def first_sentence(text, limit=110):
    text = re.sub(r"\s+", " ", text or "").strip()
    text = re.sub(r"^Issue summary:\s*", "", text)
    match = re.match(r"(.+?[.!?])(\s|$)", text)
    sentence = match.group(1) if match else text
    if len(sentence) > limit:
        sentence = sentence[:limit].rsplit(" ", 1)[0] + " ..."
    return sentence


def kernel_summary(text, limit=80):
    """Subject line of a kernel CVE ("Bluetooth: L2CAP: ...") or first sentence."""
    match = re.search(r"Bluetooth:[^\n]*", text or "")
    if match:
        line = match.group(0).strip()
        return line if len(line) <= limit else line[:limit].rsplit(" ", 1)[0] + " ..."
    return first_sentence(text, limit)


def read_commit(path):
    info = {}
    for line in path.read_text().splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            info[key.strip()] = value.strip()
    return info


def score(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return -1.0


def fmt_score(value):
    return f"{value:.1f}" if value >= 0 else "--"


def short_path(path):
    match = re.search(r"code/.*", path.replace("\\", "/"))
    return match.group(0) if match else path


# ------------------------------------------------------------------ ESP32 --
def esp32(esp, out, facts):
    commit = read_commit(esp / "commit.txt")
    facts["espscandate"] = commit.get("date", "")[:10]
    facts["espsbomtool"] = commit.get("esp-idf-sbom", "")
    facts["espcppcheck"] = commit.get("cppcheck", "")

    # SBOM (SPDX tag-value)
    packages, name = [], None
    for line in (esp / "sbom.spdx").read_text().splitlines():
        if line.startswith("PackageName:"):
            if name is not None:
                packages.append((name, ""))
            name = line.split(":", 1)[1].strip()
        elif line.startswith("PackageVersion:") and name is not None:
            packages.append((name, line.split(":", 1)[1].strip()))
            name = None
    if name is not None:
        packages.append((name, ""))
    facts["espsbompackages"] = str(len(packages))
    facts["espsbomcomponents"] = str(sum(1 for n, _ in packages if n.startswith("component-")))
    libs = [(n, v) for n, v in packages
            if not n.startswith(("component-", "submodule-", "project-"))]
    (out / "esp_sbom_libs.tex").write_text(
        "".join(f"{tex(n)} & {tex(v)} \\\\\n" for n, v in libs))
    rows = []
    for i in range(0, len(packages), 2):
        pair = packages[i:i + 2] + [("", "")]
        rows.append(f"{tex(pair[0][0])} & {tex(pair[0][1])} & {tex(pair[1][0])} & {tex(pair[1][1])} \\\\\n")
    (out / "esp_sbom_full.tex").write_text("".join(rows))

    # CVEs
    data = json.loads((esp / "cves.json").read_text())
    facts["espcvedate"] = data.get("date", "")[:10]
    records = [r for r in data["records"] if r.get("cve_id")]
    found = [r for r in records if r["vulnerable"] == "YES"]
    excluded = [r for r in records if r["vulnerable"] == "EXCLUDED"]
    facts["espcvefound"] = str(len(found))
    facts["espcveexcluded"] = str(len(excluded))
    facts["espcvepackages"] = str(data.get("cves_summary", {}).get("packages_count", ""))
    records.sort(key=lambda r: (r["vulnerable"] != "YES", -score(r["cvss_base_score"]), r["cve_id"]))
    lines = []
    scored = [r for r in records if score(r["cvss_base_score"]) >= 0]
    for r in scored:
        status = "found" if r["vulnerable"] == "YES" else "excluded"
        lines.append(f"{tex(r['cve_id'])} & {tex(r['pkg_name'])} {tex(r['pkg_version'])} & "
                     f"{fmt_score(score(r['cvss_base_score']))} & {status} \\\\\n")
    # CVEs without a CVSS score: one row per package (as in the NVD, no score published)
    unscored = defaultdict(list)
    for r in records:
        if score(r["cvss_base_score"]) < 0:
            status = "found" if r["vulnerable"] == "YES" else "excluded"
            unscored[(r["pkg_name"], r["pkg_version"], status)].append(r["cve_id"])
    for (name, version, status), cves in sorted(unscored.items()):
        lines.append(f"{tex(', '.join(sorted(cves)))} & {tex(name)} {tex(version)} & -- & {status} \\\\\n")
    (out / "esp_cves.tex").write_text("".join(lines))


# ----------------------------------------------------------- Raspberry Pi --
def raspberry_pi(pi, out, facts):
    commit = read_commit(pi / "commit.txt")
    facts["piscandate"] = commit.get("date", "")[:10]
    facts["picppcheck"] = commit.get("cppcheck", "")
    facts["pigrype"] = commit.get("grype", "").replace("Application:", "").strip() or "unknown"

    libs = defaultdict(list)
    versions, sources = {}, {}
    with open(pi / "sbom.csv") as f:
        for row in csv.DictReader(f):
            package = row["package"] or "libc6"
            if not row["package"] and "libc6" in versions:
                row["version"], row["source_package"] = versions["libc6"], sources["libc6"]
            libs[package].append(Path(row["library"]).name)
            versions[package] = row["version"]
            sources[package] = row["source_package"]
    facts["pipackages"] = str(len([p for p in libs if not p.startswith("(")]))
    facts["pilibraries"] = str(sum(len(v) for v in libs.values()))
    (out / "pi_sbom.tex").write_text("".join(
        f"{tex(p)} & {tex(versions[p])} & {tex(sources[p])} & \\texttt{{{tex(', '.join(sorted(libs[p])))}}} \\\\\n"
        for p in sorted(libs)))

    data = json.loads((pi / "cves.json").read_text())
    rows = []
    for match in data.get("matches", []):
        vuln, artifact = match["vulnerability"], match["artifact"]
        related = match.get("relatedVulnerabilities", [])
        scores = [c["metrics"]["baseScore"] for c in vuln.get("cvss", [])]
        scores += [c["metrics"]["baseScore"] for r in related for c in r.get("cvss", [])]
        epss = max([e.get("epss", 0) for e in vuln.get("epss", [])], default=0)
        desc = related[0].get("description") if related else vuln.get("description")
        name = artifact["name"]
        if name.startswith("linux-image-"):
            name = "linux-raspi (kernel)"
        fix = vuln.get("fix", {})
        fixed_in = ", ".join(fix.get("versions", [])) if fix.get("state") == "fixed" else ""
        rows.append((max(scores, default=-1.0), epss, vuln["id"], name,
                     vuln.get("severity", ""), fixed_in, desc))
    # Kernel: Ubuntu assigns many CVEs to the kernel package; only the
    # Bluetooth subsystem is reachable from outside (TB1), so only those are
    # listed and ranked (the total is given in the text).
    kernel = [r for r in rows if r[3].startswith("linux-")]
    facts["pikernelcves"] = str(len(kernel))
    kernel_bt = [r for r in kernel if "bluetooth" in (r[6] or "").lower()]
    kernel_bt.sort(key=lambda r: (-r[0], -r[1], r[2]))
    facts["pikernelbtcves"] = str(len(kernel_bt))
    facts["pikernelbtfixed"] = str(len([r for r in kernel_bt if r[5]]))
    facts["pikernelfixversion"] = ", ".join(sorted({r[5] for r in kernel_bt if r[5]})) or "none"
    rows = [r for r in rows if not r[3].startswith("linux")]
    rows.sort(key=lambda r: (-r[0], -r[1], r[2]))
    facts["picves"] = str(len(rows))
    facts["picvepackages"] = str(len({r[3] for r in rows}))
    (out / "pi_cves.tex").write_text("".join(
        f"{tex(cve)} & {tex(pkg)} & {fmt_score(sc)} & {tex(sev)} & {tex(first_sentence(desc, 38))} \\\\\n"
        for sc, _, cve, pkg, sev, _, desc in rows))
    (out / "pi_kernel_cves.tex").write_text("".join(
        f"{tex(cve)} & {fmt_score(sc)} & {tex(fixed or 'not fixed')} & {tex(kernel_summary(desc))} \\\\\n"
        for sc, _, cve, _, _, fixed, desc in kernel_bt))


# --------------------------------------------------------------- cppcheck --
def cppcheck(results, out, facts):
    rows = []
    for device, label in (("esp32", "ESP32"), ("raspberry-pi", "RPi")):
        path = results / device / "cppcheck_findings.csv"
        if not path.exists():
            continue
        with open(path) as f:
            for row in csv.DictReader(f):
                rows.append((label, row))
        counts = Counter(r["severity"] for d, r in rows if d == label)
        facts["scaesp" if label == "ESP32" else "scarpi"] = ", ".join(
            f"{counts[s]} {s}" for s in SEVERITY_ORDER if counts[s]) or "none"
    rank = {s: i for i, s in enumerate(SEVERITY_ORDER)}
    rows.sort(key=lambda dr: (rank.get(dr[1]["severity"], 99), dr[1]["id"], dr[0],
                              dr[1]["file"], int(dr[1]["line"] or 0)))
    facts["scatotal"] = str(len(rows))
    # one row per finding type (severity, id); locations of all occurrences
    groups = {}
    for device, r in rows:
        key = (r["severity"], r["id"])
        groups.setdefault(key, []).append((device, r))
    lines = []
    for i, ((severity, fid), items) in enumerate(groups.items(), 1):
        by_file = {}
        for device, r in items:
            path = short_path(r["file"])
            for prefix in ("code/esp32/components/", "code/esp32/", "code/raspberry-pi/src/", "code/"):
                if path.startswith(prefix):
                    path = path[len(prefix):]
                    break
            by_file.setdefault(path, []).append(r["line"])
        places = [f"{path}:{', '.join(lines_)}" for path, lines_ in by_file.items()]
        messages = {r["message"] for _, r in items}
        message = items[0][1]["message"] if len(messages) == 1 else \
            re.sub(r"'[^']*'", "'...'", items[0][1]["message"])
        message = message.split(". However")[0]
        devices = ", ".join(sorted({d for d, _ in items}))
        where = "; ".join(tex(p) for p in places).replace("/", "/{}\\allowbreak{}")
        lines.append(f"{i} & {tex(fid)} \\newline ({len(items)}$\\times$) & {tex(severity)} & {devices} & "
                     f"\\texttt{{{where}}} & {tex(message)} \\\\\n")
    facts["scagroups"] = str(len(groups))
    (out / "cppcheck.tex").write_text("".join(lines))


def main():
    results = Path(sys.argv[1])
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else \
        Path(__file__).resolve().parents[3] / "docs" / "security" / "generated"
    out.mkdir(parents=True, exist_ok=True)
    facts = {}
    for device in ("esp32", "raspberry-pi"):
        if (results / device / "commit.txt").exists():
            info = read_commit(results / device / "commit.txt")
            facts["scancommit"] = info.get("commit", "")
            tag = info.get("tag", "")
            facts["scantag"] = "none" if (not tag or facts["scancommit"].startswith(tag)) else tag
    if (results / "esp32").exists():
        esp32(results / "esp32", out, facts)
    if (results / "raspberry-pi").exists():
        raspberry_pi(results / "raspberry-pi", out, facts)
    cppcheck(results, out, facts)
    if facts.get("espcppcheck") and facts.get("picppcheck") and facts["espcppcheck"] != facts["picppcheck"]:
        print(f"WARNING: different cppcheck versions: {facts['espcppcheck']} / {facts['picppcheck']}")
    (out / "facts.tex").write_text(
        "% generated by code/tests/security/results_to_latex.py - do not edit\n" +
        "".join(f"\\newcommand{{\\{k}}}{{{tex(v)}}}\n" for k, v in sorted(facts.items())))
    print(f"written to {out}")
    for k, v in sorted(facts.items()):
        print(f"  {k} = {v}")


if __name__ == "__main__":
    main()
