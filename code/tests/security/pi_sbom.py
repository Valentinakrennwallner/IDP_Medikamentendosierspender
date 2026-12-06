#!/usr/bin/env python3
"""SBOM for the Raspberry Pi gateway.

Resolves every shared library the binary loads (ldd, includes libraries that
are pulled in indirectly, e.g. by libcurl) to its Ubuntu package and writes:
  sbom.csv          library, package, version, source package
  sbom_purls.txt    package URLs, input for grype (CVE matching)

Usage: pi_sbom.py <binary> <output dir>
"""
import csv
import subprocess
import sys
from pathlib import Path


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True, check=False).stdout


def libraries(binary):
    libs = []
    for line in run("ldd", binary).splitlines():
        parts = line.split("=>")
        path = parts[1].split("(")[0].strip() if len(parts) == 2 else line.split("(")[0].strip()
        if path.startswith("/"):
            libs.append(path)
    return libs


def package_of(path):
    real = str(Path(path).resolve())
    for candidate in (path, real, real.replace("/usr/lib", "/lib", 1),
                      path.replace("/lib/", "/usr/lib/", 1)):
        out = run("dpkg", "-S", candidate).strip()
        if out:
            # "libssl3t64:arm64: /usr/lib/..." -> "libssl3t64:arm64"
            return out.splitlines()[0].split(": ")[0].split(",")[0].strip()
    return None


def main():
    binary, out_dir = sys.argv[1], Path(sys.argv[2])
    distro = run("sh", "-c", ". /etc/os-release && echo $ID-$VERSION_ID").strip()
    rows, purls = [], set()
    for lib in libraries(binary):
        pkg = package_of(lib)
        if pkg is None:
            rows.append([lib, "unknown", "", "", ""])
            continue
        fields = run("dpkg-query", "-W", "-f=${Package}\t${Version}\t${source:Package}\t${Architecture}", pkg)
        name, version, source, arch = (fields.split("\t") + ["", "", "", ""])[:4]
        rows.append([lib, name, version, source, arch])
        purls.add(f"pkg:deb/ubuntu/{name}@{version}?arch={arch}&upstream={source}&distro={distro}")

    with open(out_dir / "sbom.csv", "w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["library", "package", "version", "source_package", "arch"])
        writer.writerows(sorted(rows, key=lambda r: r[1]))
    (out_dir / "sbom_purls.txt").write_text("\n".join(sorted(purls)) + "\n")
    print(f"{len(rows)} libraries, {len(purls)} packages")


if __name__ == "__main__":
    main()
