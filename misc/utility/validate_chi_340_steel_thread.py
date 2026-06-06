#!/usr/bin/env python3
"""Validate the CHI-340 steel-thread contract.

The manifest is intentionally data-only so CI can prove the Godot runtime lane
keeps the self-improvement loop inside the v-sekai-multiplayer-fabric org before
individual module or sandbox artifacts are wired into downstream repositories.
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import Counter
from pathlib import Path
from typing import Any
from urllib.parse import urlparse


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_MANIFEST = REPO_ROOT / ".github" / "steel_thread" / "chi_340_manifest.json"
ALLOWED_CLASSIFICATIONS = {"migrate_now", "migrate_later", "host_infrastructure", "reference_only", "discard"}
REQUIRED_REPOS = {
    "godot",
    "vsekai-godot-mcp",
    "godot-sandbox-programs",
    "godot-sandbox-gdscript-compiler",
    "idtx-flow",
    "openusd-fabric",
    "zone-backend",
    "zone-backend-image",
    "cockroach-crdb-image",
    "sccache-cache-image",
    "restic-backup-image",
    "infra",
    "linux-base-image",
    "zone-server",
    "zone-baker",
}
REQUIRED_ARTIFACT_KINDS = {
    "sandbox_elf",
    "host_runtime_module",
    "vm_image",
    "s3_compatible_image",
    "content_transport",
}
REQUIRED_CHECKS = {
    "org_scope",
    "branch_classification",
    "sandbox_surface",
    "host_infrastructure_boundary",
    "runtime_module_artifact_lane",
    "sandbox_elf_artifact_lane",
    "uro_lane",
    "crdb_lane",
    "s3_compatible_lane",
    "harvester_lane",
    "mediated_safe_runtime_output",
}


class ManifestError(ValueError):
    """A validation error in the CHI-340 manifest."""


def _require(condition: bool, message: str, errors: list[str]) -> None:
    if not condition:
        errors.append(message)


def _as_list(manifest: dict[str, Any], key: str, errors: list[str]) -> list[dict[str, Any]]:
    value = manifest.get(key)
    if not isinstance(value, list):
        errors.append(f"{key} must be a list")
        return []
    dict_items = [item for item in value if isinstance(item, dict)]
    if len(dict_items) != len(value):
        errors.append(f"{key} must contain only objects")
    return dict_items


def _assert_org_url(url: str, org: str, label: str, errors: list[str]) -> None:
    parsed = urlparse(url)
    _require(parsed.scheme == "https", f"{label} must use https: {url}", errors)
    _require(parsed.netloc == "github.com", f"{label} must point at github.com: {url}", errors)
    path_parts = [part for part in parsed.path.split("/") if part]
    _require(len(path_parts) >= 2, f"{label} must include org/repo path: {url}", errors)
    if path_parts:
        _require(path_parts[0] == org, f"{label} must stay inside {org}: {url}", errors)


def validate_manifest(manifest: dict[str, Any]) -> dict[str, Any]:
    errors: list[str] = []

    issue = manifest.get("issue")
    org = manifest.get("org")
    org_url = manifest.get("org_url")
    _require(issue == "CHI-340", "issue must be CHI-340", errors)
    _require(
        isinstance(org, str) and org == "v-sekai-multiplayer-fabric",
        "org must be v-sekai-multiplayer-fabric",
        errors,
    )
    _require(isinstance(org_url, str), "org_url must be present", errors)
    if isinstance(org_url, str) and isinstance(org, str):
        parsed_org_url = urlparse(org_url)
        _require(parsed_org_url.scheme == "https", "org_url must use https", errors)
        _require(parsed_org_url.netloc == "github.com", "org_url must point at github.com", errors)
        _require(parsed_org_url.path.strip("/") == org, "org_url must point at the exact org", errors)

    loop_steps = manifest.get("ordered_loop")
    _require(
        isinstance(loop_steps, list) and len(loop_steps) >= 10,
        "ordered_loop must contain the full playable loop",
        errors,
    )
    if isinstance(loop_steps, list):
        loop_text = "\n".join(str(step).lower() for step in loop_steps)
        for keyword in ("sandbox", "http/3", "openusd", "uro", "crdb", "s3", "harvester"):
            _require(keyword in loop_text, f"ordered_loop must mention {keyword}", errors)

    repos = _as_list(manifest, "required_repositories", errors)
    repo_names = {str(repo.get("name")) for repo in repos}
    missing_repos = sorted(REQUIRED_REPOS - repo_names)
    _require(not missing_repos, f"required_repositories missing: {', '.join(missing_repos)}", errors)
    for repo in repos:
        name = str(repo.get("name", ""))
        url = repo.get("url")
        role = repo.get("role")
        _require(bool(name), "repository entries need names", errors)
        _require(isinstance(role, str) and bool(role.strip()), f"repository {name} needs a role", errors)
        if isinstance(url, str) and isinstance(org, str):
            _assert_org_url(url, org, f"repository {name}", errors)
        else:
            errors.append(f"repository {name} needs a URL")

    branch_conversions = _as_list(manifest, "branch_conversions", errors)
    branch_names = [str(item.get("branch", "")) for item in branch_conversions]
    duplicate_branches = [branch for branch, count in Counter(branch_names).items() if branch and count > 1]
    _require(not duplicate_branches, f"duplicate branch conversions: {', '.join(sorted(duplicate_branches))}", errors)
    _require(
        any(item.get("branch") == "feat/sandbox" for item in branch_conversions),
        "feat/sandbox must be classified",
        errors,
    )
    _require(
        any(item.get("branch") == "feat/module-http3" for item in branch_conversions),
        "feat/module-http3 must be classified",
        errors,
    )
    _require(
        any(item.get("branch") == "feat/module-cassie" for item in branch_conversions),
        "feat/module-cassie must be classified",
        errors,
    )
    _require(
        any(item.get("classification") == "migrate_now" and item.get("ci_artifact") for item in branch_conversions),
        "at least one migrate_now branch must declare a CI artifact",
        errors,
    )
    for item in branch_conversions:
        branch = str(item.get("branch", ""))
        classification = item.get("classification")
        target = item.get("target")
        _require(branch.startswith("feat/"), f"branch must be a feat/* branch: {branch}", errors)
        _require(
            classification in ALLOWED_CLASSIFICATIONS,
            f"invalid classification for {branch}: {classification}",
            errors,
        )
        _require(isinstance(target, str) and bool(target.strip()), f"{branch} needs a target", errors)

    artifact_lanes = _as_list(manifest, "artifact_lanes", errors)
    artifact_kinds = {str(lane.get("kind")) for lane in artifact_lanes}
    missing_kinds = sorted(REQUIRED_ARTIFACT_KINDS - artifact_kinds)
    _require(not missing_kinds, f"artifact_lanes missing kinds: {', '.join(missing_kinds)}", errors)
    _require(
        any(lane.get("kind") == "sandbox_elf" and lane.get("required_for_loop") for lane in artifact_lanes),
        "artifact_lanes must require a sandbox ELF lane",
        errors,
    )
    _require(
        any(lane.get("kind") == "host_runtime_module" and lane.get("required_for_loop") for lane in artifact_lanes),
        "artifact_lanes must require a host runtime/module lane",
        errors,
    )
    _require(
        any(lane.get("kind") == "s3_compatible_image" and lane.get("required_for_loop") for lane in artifact_lanes),
        "artifact_lanes must require an org-local S3-compatible lane",
        errors,
    )
    _require(
        any(lane.get("harvester_consumed") for lane in artifact_lanes),
        "at least one artifact lane must be consumed by Harvester",
        errors,
    )
    for lane in artifact_lanes:
        name = str(lane.get("name", ""))
        repository = lane.get("repository")
        _require(bool(name), "artifact lanes need names", errors)
        _require(repository in repo_names, f"artifact lane {name} references unknown repository {repository}", errors)

    checks = manifest.get("acceptance_checks")
    _require(isinstance(checks, list), "acceptance_checks must be a list", errors)
    if isinstance(checks, list):
        missing_checks = sorted(REQUIRED_CHECKS - set(str(check) for check in checks))
        _require(not missing_checks, f"acceptance_checks missing: {', '.join(missing_checks)}", errors)

    if errors:
        raise ManifestError("\n".join(f"- {error}" for error in errors))

    return {
        "issue": issue,
        "repositories": len(repos),
        "branches": len(branch_conversions),
        "artifact_lanes": len(artifact_lanes),
        "classifications": dict(Counter(str(item["classification"]) for item in branch_conversions)),
    }


def load_manifest(path: Path = DEFAULT_MANIFEST) -> dict[str, Any]:
    with path.open("r", encoding="utf-8") as manifest_file:
        loaded = json.load(manifest_file)
    if not isinstance(loaded, dict):
        raise ManifestError("manifest root must be an object")
    return loaded


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate the CHI-340 steel-thread manifest.")
    parser.add_argument("manifest", nargs="?", type=Path, default=DEFAULT_MANIFEST)
    parser.add_argument("--summary", action="store_true", help="Print a compact JSON summary on success.")
    args = parser.parse_args()

    try:
        summary = validate_manifest(load_manifest(args.manifest))
    except (OSError, json.JSONDecodeError, ManifestError) as exc:
        print(f"CHI-340 steel-thread manifest validation failed:\n{exc}", file=sys.stderr)
        return 1

    if args.summary:
        print(json.dumps(summary, indent=2, sort_keys=True))
    else:
        print("CHI-340 steel-thread manifest validation passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
