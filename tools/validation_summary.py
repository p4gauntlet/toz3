"""Print a Markdown summary of a CTest validation run from its JUnit report."""

import sys
import xml.etree.ElementTree as ET


def summarize(report):
    tests = ET.parse(report).findall("testcase")
    failures = []
    xpasses = []
    skipped = 0
    for test in tests:
        name = test.attrib["name"].replace("`", "\\x60")
        failed = test.find("failure") is not None or test.find("error") is not None
        # The driver prints the marker last, after any validator diagnostics.
        last_line = test.findtext("system-out", "").rstrip().rpartition("\n")[2]
        if test.find("skipped") is not None:
            skipped += 1
        elif last_line.startswith("XPASS: "):
            xpasses.append((name, "fails the job in strict mode" if failed else "allowed"))
        elif failed:
            failures.append(name)

    print("## Validation results\n")
    print("| Tests | Failures | XPASS | Skipped |")
    print("| ---: | ---: | ---: | ---: |")
    print(f"| {len(tests)} | {len(failures)} | {len(xpasses)} | {skipped} |")
    if failures:
        print("\n### Failures\n")
        for name in sorted(failures):
            print(f"- `{name}`")
    if xpasses:
        print("\n### Unexpected passes (XPASS)\n")
        for name, status in sorted(xpasses):
            print(f"- `{name}` — {status}")


if __name__ == "__main__":
    summarize(sys.argv[1])
