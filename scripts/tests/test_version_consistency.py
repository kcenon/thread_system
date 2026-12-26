import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    "version_consistency",
    Path(__file__).parents[1] / "check_version_consistency.py",
)
vc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(vc)


class VersionConsistencyTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def write_repo(
        self,
        *,
        version="2.0.0",
        cmake='file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" V)\nproject(demo VERSION ${V} LANGUAGES CXX)\n',
        vcpkg=None,
        doxy="PROJECT_NUMBER = 2.0.0\n",
        changelog="# Changelog\n\n## [2.0.0] - 2026-12-26\n",
    ):
        if version is not None:
            (self.root / "VERSION").write_text(version + "\n", encoding="utf-8")
        if cmake is not None:
            (self.root / "CMakeLists.txt").write_text(cmake, encoding="utf-8")
        if vcpkg is None:
            vcpkg = {"name": "kcenon-demo", "version-semver": version or "2.0.0"}
        if vcpkg is not False:
            (self.root / "vcpkg.json").write_text(json.dumps(vcpkg), encoding="utf-8")
        if doxy is not None:
            (self.root / "Doxyfile").write_text(doxy, encoding="utf-8")
        if changelog is not None:
            (self.root / "CHANGELOG.md").write_text(changelog, encoding="utf-8")

    def test_valid_stable_repo(self):
        self.write_repo()
        res = vc.check_repo(self.root, require_semver_key=True, require_changelog=True)
        self.assertTrue(res["passed"], res["violations"])

    def test_valid_prerelease_repo(self):
        self.write_repo(
            version="2.0.0-beta.1",
            cmake="project(demo VERSION 2.0.0 LANGUAGES CXX)\n",
            vcpkg={"name": "kcenon-demo", "version-semver": "2.0.0-beta.1"},
            doxy='PROJECT_NUMBER = "@PROJECT_VERSION@"\n',
            changelog="## [2.0.0-beta.1] - 2026-12-26\n",
        )
        res = vc.check_repo(self.root, require_semver_key=True, require_changelog=True)
        self.assertTrue(res["passed"], res["violations"])

    def test_multiline_cmake_project_parsing(self):
        self.write_repo(
            version="2.0.0-rc.1",
            cmake="# project(fake VERSION 9.9.9)\nproject(\n  demo\n  VERSION 2.0.0\n  LANGUAGES CXX\n)\n",
            vcpkg={"name": "kcenon-demo", "version-semver": "2.0.0-rc.1"},
            doxy='PROJECT_NUMBER = "2.0.0"\n',
        )
        res = vc.check_repo(self.root, require_semver_key=True)
        self.assertTrue(res["passed"], res["violations"])

    def test_rejects_four_part_version_in_version_and_cmake(self):
        self.write_repo(version="0.2.0.0", vcpkg={"name": "kcenon-demo", "version-semver": "0.2.0.0"})
        res = vc.check_repo(self.root)
        self.assertFalse(res["passed"])
        self.assertTrue(any("strict 3-part SemVer" in v for v in res["violations"]))

        self.write_repo(version="0.2.0", cmake="project(demo VERSION 0.2.0.0 LANGUAGES CXX)\n",
                        vcpkg={"name": "kcenon-demo", "version-semver": "0.2.0"}, doxy="PROJECT_NUMBER = 0.2.0\n")
        res2 = vc.check_repo(self.root)
        self.assertFalse(res2["passed"])
        self.assertTrue(any("3-part numeric" in v for v in res2["violations"]))

    def test_missing_version_file_fails(self):
        self.write_repo(version=None, vcpkg={"name": "kcenon-demo", "version-semver": "2.0.0"})
        res = vc.check_repo(self.root)
        self.assertFalse(res["passed"])
        self.assertIn("missing root VERSION file", res["violations"])

    def test_vcpkg_mismatch_and_semver_key_enforcement(self):
        self.write_repo(vcpkg={"name": "kcenon-demo", "version": "2.0.0"})
        self.assertTrue(vc.check_repo(self.root, require_semver_key=False)["passed"])
        res = vc.check_repo(self.root, require_semver_key=True)
        self.assertFalse(res["passed"])
        self.assertTrue(any("version-semver" in v for v in res["violations"]))

        self.write_repo(vcpkg={"name": "kcenon-demo", "version-semver": "1.0.0"})
        res2 = vc.check_repo(self.root)
        self.assertFalse(res2["passed"])
        self.assertTrue(any("1.0.0" in v for v in res2["violations"]))

    def test_doxyfile_and_changelog_checks(self):
        self.write_repo(doxy="PROJECT_NUMBER = 1.0.0\n", changelog="## [1.0.0]\n")
        res = vc.check_repo(self.root, require_changelog=True)
        self.assertFalse(res["passed"])
        self.assertTrue(any("PROJECT_NUMBER" in v for v in res["violations"]))
        self.assertTrue(any("CHANGELOG.md" in v for v in res["violations"]))

    def test_manifest_target_and_workspace_audit(self):
        ws = self.root / "ws"
        for name, ver in (("alpha_system", "2.0.0"), ("beta_system", "1.0.0"), ("dcmtk-docker", "0.3.0")):
            d = ws / name
            d.mkdir(parents=True)
            (d / "VERSION").write_text(ver + "\n")
            (d / "CMakeLists.txt").write_text(f"project({name} VERSION {ver} LANGUAGES CXX)\n")
            (d / "vcpkg.json").write_text(json.dumps({"name": f"kcenon-{name}", "version-semver": ver}))
        manifest = self.root / "ecosystem-versions.json"
        manifest.write_text(json.dumps({
            "schema_version": 1,
            "train_version": "2.0.0",
            "repositories": {
                "alpha_system": {"version": "2.0.0", "cpp_standard": 20, "policy": "lockstep"},
                "beta_system": {"version": "2.0.0", "cpp_standard": 20, "policy": "lockstep"},
                "dcmtk-docker": {"version": "0.3.0", "cpp_standard": 17, "policy": "independent"},
            },
        }))
        out_json = self.root / "audit.json"
        with contextlib.redirect_stdout(io.StringIO()):
            code = vc.main(["--workspace", str(ws), "--manifest", str(manifest), "--json-output", str(out_json)])
        self.assertEqual(code, 1)
        data = json.loads(out_json.read_text())
        self.assertTrue(data["results"]["alpha_system"]["passed"])
        self.assertFalse(data["results"]["beta_system"]["passed"])
        self.assertNotIn("dcmtk-docker", data["results"])

        # Direct single-repo manifest check
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(
                vc.main(["--root", str(ws / "alpha_system"), "--manifest", str(manifest), "--repo", "alpha_system"]),
                0,
            )
            self.assertEqual(
                vc.main(["--root", str(ws / "beta_system"), "--manifest", str(manifest), "--repo", "beta_system"]),
                1,
            )


if __name__ == "__main__":
    unittest.main()
