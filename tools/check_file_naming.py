"""Check that project-owned source filenames are not tied to release versions."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

REPO_ROOT = Path(__file__).resolve().parents[1]
EXEMPT_PREFIXES = ("docs/", "renderer-api/abi/")
VERSION_COUPLED = re.compile(
    r"v?\d+\.\d+\.\d+|(?:^|[-_])(?:70\d|71\d)(?:[-_.]|$)|Rtxpt(?:70\d|71\d)",
    re.IGNORECASE,
)


def inventory(repo):
    result = subprocess.run(
        ["git", "-C", str(repo), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        stdout=subprocess.PIPE,
        check=True,
    )
    return sorted({os.fsdecode(path) for path in result.stdout.split(b"\0") if path})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    try:
        paths = inventory(REPO_ROOT)
    except (OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Cannot inventory repository paths: {error}\n")
    violations = [path for path in paths
                  if not path.lower().startswith(EXEMPT_PREFIXES)
                  and VERSION_COUPLED.search(Path(path).name)
                  and (REPO_ROOT / path).is_file()]
    if violations:
        print("\n".join(violations))
        print(f"Version-coupled file names: {len(violations)}", file=sys.stderr)
        return 1
    print(f"FILE_NAMING PASS inspected={len(paths)} versionCoupled=0")
    return 0


if __name__ == "__main__":
    sys.exit(main())
