from __future__ import annotations

import copy
import unittest

from misc.utility.validate_chi_340_steel_thread import ManifestError, load_manifest, validate_manifest


class TestChi340SteelThreadManifest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = load_manifest()

    def test_manifest_is_valid(self):
        summary = validate_manifest(self.manifest)

        self.assertEqual(summary["issue"], "CHI-340")
        self.assertGreaterEqual(summary["repositories"], 15)
        self.assertGreaterEqual(summary["branches"], 20)
        self.assertIn("migrate_now", summary["classifications"])
        self.assertIn("host_infrastructure", summary["classifications"])

    def test_rejects_outside_org_repositories(self):
        manifest = copy.deepcopy(self.manifest)
        manifest["required_repositories"][0]["url"] = "https://github.com/example/godot"

        with self.assertRaisesRegex(ManifestError, "must stay inside v-sekai-multiplayer-fabric"):
            validate_manifest(manifest)

    def test_requires_sandbox_and_runtime_artifact_lanes(self):
        manifest = copy.deepcopy(self.manifest)
        manifest["artifact_lanes"] = [
            lane for lane in manifest["artifact_lanes"] if lane["kind"] not in {"sandbox_elf", "host_runtime_module"}
        ]

        with self.assertRaisesRegex(ManifestError, "sandbox_elf|sandbox ELF"):
            validate_manifest(manifest)

    def test_rejects_unknown_branch_classifications(self):
        manifest = copy.deepcopy(self.manifest)
        manifest["branch_conversions"][0]["classification"] = "maybe"

        with self.assertRaisesRegex(ManifestError, "invalid classification"):
            validate_manifest(manifest)


if __name__ == "__main__":
    unittest.main()
