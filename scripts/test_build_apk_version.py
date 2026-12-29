# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the versions build-apk.sh passes to aapt2: Pision's are in app/VERSION, and a developer's package names its commit."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class ApkVersion(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        (self.root / "scripts").mkdir()
        shutil.copy(Path(__file__).with_name("build-apk.sh"), self.root / "scripts")
        (self.root / "app").mkdir()
        (self.root / "app/VERSION").write_text("name=9.8.7\ncode=2\n")
        (self.root / "app/AndroidManifest.xml").touch()
        (self.root / "app/res/xml").mkdir(parents=True)
        (self.root / "app/res/xml/shortcuts.xml").touch()
        (self.root / "scripts/package-res.py").touch()
        jar = self.root / "sdk/platforms/android-37/android.jar"
        jar.parent.mkdir(parents=True)
        jar.touch()
        tools = self.root / "sdk/build-tools/37"
        tools.mkdir(parents=True)
        for name in ("d8", "zipalign", "apksigner", "zip"):
            (tools / name).touch(mode=0o755)
        # Stop at link, before the Java and native build inputs are needed.
        aapt = tools / "aapt2"
        aapt.write_text('#!/bin/sh\n[ "$1" = link ] || exit 0\nprintf "%s\\n" "$@" > args\nexit 42\n')
        aapt.chmod(0o755)
        for name in ("dirname", "ls", "sort", "tail", "sed", "grep", "rm", "mkdir", "cat", "git", "python3"):
            (tools / name).symlink_to(shutil.which(name))
        self.env = dict(PATH=str(tools), HOME=str(self.root), ANDROID_HOME=str(self.root / "sdk"),
                        GIT_CEILING_DIRECTORIES=str(self.root.parent), GIT_CONFIG_NOSYSTEM="1")

    def check_version(self, name, code, **overrides):
        done = subprocess.run(["/bin/sh", "scripts/build-apk.sh"], cwd=self.root,
                              env={**self.env, **overrides}, capture_output=True, text=True,
                              timeout=30)
        self.assertEqual(done.returncode, 42, done.stdout + done.stderr)
        args = (self.root / "args").read_text().splitlines()
        self.assertEqual(args[args.index("--version-name") + 1], name)
        self.assertEqual(args[args.index("--version-code") + 1], code)

    def test_source_archive(self):
        self.check_version("9.8.7", "2")

    def test_missing_git(self):
        (Path(self.env["PATH"]) / "git").unlink()
        self.check_version("9.8.7", "2")

    def test_name_override(self):
        self.check_version("preview", "2", VERSION_NAME="preview")

    def test_code_override(self):
        self.check_version("9.8.7", "12", VERSION_CODE="12")

    def test_checkout(self):
        def git(*args):
            return subprocess.run(["git", "-c", "user.name=Test", "-c", "user.email=test@example.org",
                                   *args], cwd=self.root, env={**self.env, "PATH": os.environ["PATH"]},
                                  check=True, capture_output=True, text=True, timeout=30).stdout.strip()

        git("init")
        git("add", "app")
        git("commit", "-m", "first")
        self.check_version("9.8.7-dev-g" + git("rev-parse", "--short", "HEAD"), "2")  # one commit: the file's code is higher
        git("commit", "--allow-empty", "-m", "second")
        git("commit", "--allow-empty", "-m", "third")
        self.check_version("9.8.7-dev-g" + git("rev-parse", "--short", "HEAD"), "3")
        (self.root / "app/VERSION").write_text("name=9.8.8\ncode=2\n")
        self.check_version("9.8.8-dev-g" + git("rev-parse", "--short", "HEAD") + "-dirty", "3")
        self.check_version("release", "23", VERSION_NAME="release", VERSION_CODE="23")


if __name__ == "__main__":
    unittest.main()
