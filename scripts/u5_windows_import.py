# SPDX-License-Identifier: GPL-3.0-only
"""Resolve a Windows runner stop IAT RVA against GNU objdump -p output."""
import argparse
import re
import subprocess


def resolve_import(report, rva):
    module = None
    for line in report.splitlines():
        header = re.fullmatch(r"\s*DLL Name:\s*(\S+)\s*", line)
        if header:
            module = header.group(1)
            continue
        entry = re.fullmatch(r"\s*([0-9a-fA-F]+)\s+<none>\s+[0-9a-fA-F]+\s+(\S+)\s*", line)
        if module and entry and int(entry.group(1), 16) == rva:
            return module + "!" + entry.group(2)
    raise ValueError(f"no named import at IAT RVA {rva:#x}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("iat_rva", type=lambda value: int(value, 0))
    args = parser.parse_args()
    from pathlib import Path
    result = subprocess.run(["objdump", "-p", str(Path(args.binary).resolve())],
                            capture_output=True, text=True, check=True)
    try:
        print(resolve_import(result.stdout, args.iat_rva))
    except ValueError as error:
        parser.exit(1, str(error) + "\n")
