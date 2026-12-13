import unittest

from vcmi_updates.decide import decide, parse_request
from vcmi_updates.manifests import BuildFile, Manifest
from vcmi_updates.records import Release, Section
from vcmi_updates.store import BranchIndex, OfferedRelease, Snapshot

DOWNLOAD_URL = "https://download.vcmi.eu"
HASH = "0" * 64


def build_file(branch, commit, extension):
    return BuildFile(f"windows-x64/VCMI-branch-{branch}-{commit}.{extension}", HASH, 1000)


def windows_builds(branch, commit):
    return {"windows-x64": {"installer": build_file(branch, commit, "exe"),
                            "package": build_file(branch, commit, "zip")}}


def release(version, commit, status="published", partial=False, platforms=None, common_action=None):
    return Release(tuple(int(part) for part in version.split(".")), version, commit, "2026-11-20", status, partial,
                   Section(common_action, ("common note",)), platforms or {}, f"## {version}")


def offered(record):
    return OfferedRelease(record, windows_builds("master", record.commit))


def manifest(branch, commit, run):
    return Manifest(branch, commit, run, "2026-11-20T14:03:11Z", "1.8.0", windows_builds(branch, commit))


def branch_index(*manifests):
    latest = {}
    for entry in sorted(manifests, key=lambda item: item.run, reverse=True):
        for key, files in entry.builds.items():
            for kind, file in files.items():
                latest.setdefault((key, kind), (entry, file))
    return BranchIndex({entry.commit: entry.run for entry in manifests}, latest)


def snapshot(releases=(), branches=None):
    return Snapshot(sorted(releases, key=lambda item: item.release.version, reverse=True), branches or {}, DOWNLOAD_URL, "https://vcmi.eu/changelog", None)


def request(**overrides):
    params = {"version": "1.8.0", "os": "windows", "arch": "x64", "dist": "installer"}
    params.update(overrides)
    return parse_request(params)


class TestParseRequest(unittest.TestCase):
    def test_invalid_parameters(self):
        self.assertIsNone(request(version="1.8"))
        self.assertIsNone(request(os="beos"))
        self.assertIsNone(request(dist="steam"))
        self.assertIsNone(request(channel="develop"))
        self.assertIsNone(request(channel="develop", commit="ABCDEF0"))

    def test_stable_ignores_commit(self):
        self.assertIsNone(request(commit="abcdef0").commit)


class TestReleases(unittest.TestCase):
    def test_only_newer_published_release_is_offered(self):
        data = snapshot([offered(release("1.8.0", "aaaaaaa")), offered(release("1.8.2", "ccccccc", status="draft"))])
        self.assertEqual(decide(request(), data), {"status": "none"})

        data = snapshot([offered(release("1.8.0", "aaaaaaa")), offered(release("1.8.1", "bbbbbbb"))])
        response = decide(request(), data)
        self.assertEqual(response["version"], "1.8.1")
        self.assertEqual(response["action"], "install")
        self.assertEqual(response["url"], f"{DOWNLOAD_URL}/branch/master/windows-x64/VCMI-branch-master-bbbbbbb.exe")
        self.assertEqual(response["sha256"], HASH)

    def test_changelog_is_cumulative(self):
        data = snapshot([offered(release("1.8.1", "bbbbbbb")), offered(release("1.8.2", "ccccccc"))])
        self.assertEqual(decide(request(), data)["changelog"], "## 1.8.2\n## 1.8.1")

    def test_action_by_distribution(self):
        data = snapshot([offered(release("1.8.1", "bbbbbbb"))])
        package = decide(request(dist="package"), data)
        self.assertEqual(package["action"], "download")
        self.assertTrue(package["url"].endswith(".zip"))
        external = decide(request(dist="unknown"), data)
        self.assertEqual(external["action"], "external")
        self.assertNotIn("url", external)

    def test_record_lowers_action(self):
        record = release("1.8.1", "bbbbbbb", platforms={"windows": Section("download", ("windows note",))})
        response = decide(request(), snapshot([offered(record)]))
        self.assertEqual(response["action"], "download")
        self.assertTrue(response["url"].endswith(".exe"))
        self.assertEqual(response["notes"], ["common note", "windows note"])

    def test_partial_release_applies_only_to_listed_platforms(self):
        record = release("1.8.1", "bbbbbbb", partial=True, platforms={"windows-arm64": Section(None, ())})
        self.assertEqual(decide(request(), snapshot([offered(record)])), {"status": "none"})

    def test_missing_file_is_external(self):
        data = snapshot([OfferedRelease(release("1.8.1", "bbbbbbb"), {})])
        self.assertEqual(decide(request(), data)["action"], "external")


class TestBranches(unittest.TestCase):
    def setUp(self):
        self.data = snapshot(branches={"beta": branch_index(),
                                       "develop": branch_index(manifest("develop", "aaaaaaa", 10),
                                                               manifest("develop", "bbbbbbb", 20))})

    def test_newer_build_is_offered(self):
        response = decide(request(channel="develop", commit="aaaaaaa"), self.data)
        self.assertEqual(response["status"], "update")
        self.assertEqual(response["commit"], "bbbbbbb")
        self.assertEqual(response["action"], "install")
        self.assertEqual(response["url"], f"{DOWNLOAD_URL}/branch/develop/windows-x64/VCMI-branch-develop-bbbbbbb.exe")
        self.assertEqual(response["changelogUrl"], "https://github.com/vcmi/vcmi/compare/aaaaaaa...bbbbbbb")

    def test_latest_build_is_not_offered(self):
        self.assertEqual(decide(request(channel="develop", commit="bbbbbbb"), self.data), {"status": "none"})

    def test_unknown_commit_gets_latest_build(self):
        self.assertEqual(decide(request(channel="develop", commit="1234567"), self.data)["commit"], "bbbbbbb")

    def test_store_distributions_are_not_offered_branch_builds(self):
        self.assertEqual(decide(request(channel="develop", commit="aaaaaaa", dist="googleplay"), self.data),
                         {"status": "none"})

    def test_platform_missing_from_latest_manifest(self):
        older = manifest("develop", "aaaaaaa", 10)
        newer = Manifest("develop", "bbbbbbb", 20, "2026-11-21T00:00:00Z", "1.8.0", {})
        data = snapshot(branches={"develop": branch_index(older, newer)})
        self.assertEqual(decide(request(channel="develop", commit="1234567"), data)["commit"], "aaaaaaa")

    def test_branch_without_builds(self):
        self.assertEqual(decide(request(channel="beta", commit="aaaaaaa"), self.data), {"status": "none"})


if __name__ == "__main__":
    unittest.main()
