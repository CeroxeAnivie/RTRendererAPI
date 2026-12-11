"""Verify the pinned RTXPT Git export or a checkout and its recursive submodules."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SDK_ROOT = "build/upstream-rtxpt/source"
PINNED_COMMIT = "303b408ab81790a5051abd7573830b7a4112eb8e"
PINNED_RELEASE = "v.1.9.0"

# The official CMake build can generate/download these files outside core source.
GENERATED_ROOTS = (
    "bin/", "bin_arm64/", "External/dxc/", "External/AgilitySDK/",
    "External/Streamline/", "External/Streamline-arm64/",
)
GENERATED_FILES = (
    "Support/denoiser_OptiX/Denoiser.exe", "External/Omm.cfg",
    "External/Nrd/Shaders/NRDConfig.hlsli",
)
SUBMODULE_STATUS = re.compile(r"([-+U ])([0-9a-f]{40}) (.+?)(?: \(.*\))?")


def file_sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def audit_export(sdk, manifest_path):
    manifest_bytes = manifest_path.read_bytes()
    manifest = json.loads(manifest_bytes)
    if (manifest.get("format") != "rtr-upstream-git-export-v1"
            or manifest.get("commit") != PINNED_COMMIT or manifest.get("release") != PINNED_RELEASE):
        raise ValueError("The source export manifest does not identify the pinned official release.")
    if Path(manifest["sourceRoot"]).resolve() != sdk:
        raise ValueError("Source export manifest root mismatch.")
    if not manifest["files"]:
        raise ValueError("The source export manifest is empty.")

    expected_paths = set()
    for entry in manifest["files"]:
        relative = Path(entry["path"].replace("\\", "/"))
        path = sdk / relative
        if relative.anchor or ".." in relative.parts or not path.resolve().is_relative_to(sdk):
            raise ValueError(f"Source manifest contains an out-of-tree path: {relative}")
        if relative in expected_paths:
            raise ValueError(f"Source manifest contains a duplicate path: {relative}")
        expected_paths.add(relative)
        if (not path.is_file() or path.stat().st_size != entry["bytes"]
                or file_sha256(path) != entry["sha256"]):
            raise ValueError(f"Official source file differs from its Git export: {path}")

    unexpected = []
    generated_roots = {Path(root) for root in GENERATED_ROOTS}
    generated_files = {Path(name) for name in GENERATED_FILES}

    # os.walk exposes traversal errors and lets generated directories be skipped entirely.
    def raise_walk_error(error):
        raise error

    for root, directories, files in os.walk(sdk, onerror=raise_walk_error):
        for name in sorted(directories + files):
            path = Path(root, name)
            relative = path.relative_to(sdk)
            if name in directories and (path.is_symlink() or path.is_junction() or relative in generated_roots):
                directories.remove(name)
                if relative not in generated_roots:
                    unexpected.append(relative.as_posix())
            elif name in files and relative not in expected_paths and relative not in generated_files:
                unexpected.append(relative.as_posix())
            if len(unexpected) == 10:
                break
        if len(unexpected) == 10:
            break
    if unexpected:
        raise ValueError(f"Unexpected files inside official source export: {', '.join(unexpected)}")

    return {
        "SdkRoot": str(sdk),
        "Release": PINNED_RELEASE,
        "Commit": PINNED_COMMIT,
        "Repositories": sum(repo.get("exported") is not False for repo in manifest["repositories"]),
        "VerifiedFiles": len(expected_paths),
        "ManifestSha256": hashlib.sha256(manifest_bytes).hexdigest(),
        "OriginalFilesUnmodified": True,
        "UnexpectedSourceFiles": 0,
        "SceneAssets": "Supplied separately by the verified official release runtime; not core compilation inputs.",
    }


def run_git(path, *args):
    result = subprocess.run(["git", "-C", str(path), *args], capture_output=True, check=False)
    if result.returncode:
        detail = os.fsdecode(result.stderr).strip()
        raise RuntimeError(f"git {' '.join(args)} failed in {path} ({result.returncode}): {detail}")
    return os.fsdecode(result.stdout)


def audit_checkout(sdk):
    if run_git(sdk, "rev-parse", "HEAD").strip() != PINNED_COMMIT:
        raise ValueError(f"RTXPT must use the pinned official {PINNED_RELEASE} commit.")
    scopes = [sdk]
    for line in run_git(sdk, "submodule", "status", "--recursive").splitlines():
        match = SUBMODULE_STATUS.fullmatch(line)
        if match and match[1] == "-" and match[3] == "Assets":
            continue
        if not match or match[1] != " ":
            raise ValueError(f"Missing or mismatched upstream submodule: {line}")
        path = (sdk / match[3]).resolve(strict=True)
        if not path.is_relative_to(sdk) or path == sdk:
            raise ValueError(f"Submodule path is outside the upstream checkout: {line}")
        scopes.append(path)

    for scope in scopes:
        # Generated/untracked dependencies are allowed. Check index and worktree separately
        # so a staged edit cannot be masked by restoring those bytes in the worktree.
        for args in (("--cached", "HEAD"), ()):
            result = subprocess.run(
                ["git", "-C", str(scope), "diff", "--quiet", "--ignore-submodules=all", *args, "--", "."],
                check=False,
            )
            if result.returncode:
                raise ValueError(f"Upstream tracked files differ or could not be checked: {scope}")

    return {
        "SdkRoot": str(sdk),
        "Release": PINNED_RELEASE,
        "Commit": PINNED_COMMIT,
        "Repositories": len(scopes),
        "TrackedSourcesUnmodified": True,
    }


def assert_rtxpt_upstream(sdk_root=DEFAULT_SDK_ROOT, source_manifest=None):
    """Return audit evidence; relative inputs are resolved against the repository root."""
    sdk = (REPO_ROOT / sdk_root).resolve(strict=True)
    manifest = REPO_ROOT / source_manifest if source_manifest else sdk.parent / "source-manifest.json"
    if os.path.lexists(sdk / ".git"):
        return audit_checkout(sdk)
    return audit_export(sdk, manifest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk-root", default=DEFAULT_SDK_ROOT)
    parser.add_argument("--source-manifest")
    options = parser.parse_args()
    try:
        print(json.dumps(assert_rtxpt_upstream(options.sdk_root, options.source_manifest), indent=2))
    except (OSError, ValueError, RuntimeError, KeyError, TypeError) as error:
        parser.exit(1, f"RTXPT upstream audit failed: {error}\n")


if __name__ == "__main__":
    main()
