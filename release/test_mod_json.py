#!/usr/bin/env python3
"""mod_json.py on made-up releases, with keys of its own: what it lists, signs and refuses. No network, and never the
mod's own key. Without OpenSSL 3 the signature's tests are skipped (macOS's own openssl is LibreSSL)."""
import base64
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mod_json  # noqa: E402

try:
    mod_json.openssl()
    NO_OPENSSL = None
except mod_json.Failed as e:
    NO_OPENSSL = str(e)


class ModJson(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="mod-json-test-")
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.out = os.path.join(self.dir, "assets")
        os.mkdir(self.out)
        self.listed, self.version = mod_json.release()[0], "999.10.0"
        self.trust(self.listed["public_key"])
        self.names = [f["name"].replace("{version}", self.version) for f in self.listed["files"]]
        for i, name in enumerate(self.names):
            self.write(name, b"file %d" % i)
        env = os.environ.pop("MOD_SIGNING_KEY", None)
        if env is not None:
            self.addCleanup(os.environ.__setitem__, "MOD_SIGNING_KEY", env)

    def trust(self, public, **changed):
        """files.json with this public key (and what else is CHANGED), and the made-up VERSION"""
        if not hasattr(self, "real"):
            self.real = mod_json.release
            self.addCleanup(setattr, mod_json, "release", self.real)
        self.now = dict(self.listed, public_key=public, **changed)
        mod_json.release = lambda: (self.now, self.version)

    def write(self, name, data):
        with open(os.path.join(self.out, name), "wb") as f:
            f.write(data)

    def read(self, name):
        with open(os.path.join(self.out, name), "rb") as f:
            return f.read()

    def run_tool(self, *args):
        """(exit status, what it printed, what it said on stderr)"""
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = mod_json.main(list(args))
        return status, out.getvalue(), err.getvalue()

    def key(self, name="test.key", trusted=True):
        """A new key's file; with TRUSTED, the public key of files.json for this test"""
        path = os.path.join(self.dir, name)
        status, public, err = self.run_tool("keygen", path)
        self.assertEqual(status, 0, err)
        if trusted:
            self.trust(public.strip())
        return path

    def test_files_json(self):
        self.assertEqual(len(mod_json.raw_key(self.listed["public_key"], "the key")), 32)
        places = [(f["system"], f["machine"]) for f in self.listed["files"]]
        self.assertEqual(sorted(places), [("linux", "aarch64"), ("linux", "x86_64"), ("macos", "arm64")])
        for f in self.listed["files"]:
            self.assertIn("{version}", f["name"])
            self.assertEqual(sorted(f["needs"]), ["learn-play", "mac"])
            for v in f["needs"].values():
                self.assertTrue(re.fullmatch(r"\d+\.\d+\.\d+", v), v)

    def test_make(self):
        self.write("mod.json.sig", b"an old one")
        self.assertEqual(self.run_tool("make", self.out), (0, "", ""))
        said = json.loads(self.read("mod.json"))
        self.assertEqual((said["format"], said["mod"], said["version"]), (1, self.listed["mod"], self.version))
        self.assertEqual([f["name"] for f in said["files"]], self.names)
        for i, f in enumerate(said["files"]):
            self.assertEqual((f["size"], f["sha256"]), (6, hashlib.sha256(b"file %d" % i).hexdigest()))
            self.assertEqual(f["needs"], self.listed["files"][i]["needs"])
        self.assertFalse(os.path.exists(os.path.join(self.out, "mod.json.sig")))

    def test_make_wants_every_file(self):
        self.write(self.names[1], b"")
        self.assertIn("is empty", self.run_tool("make", self.out)[2])
        os.unlink(os.path.join(self.out, self.names[1]))
        status, _, err = self.run_tool("make", self.out)
        self.assertEqual(status, 1)
        self.assertIn(self.names[1], err)
        self.assertFalse(os.path.exists(os.path.join(self.out, "mod.json")))

    def test_sign_wants_a_key(self):
        self.run_tool("make", self.out)
        status, _, err = self.run_tool("sign", self.out)
        self.assertEqual(status, 1)
        self.assertIn("no signing key", err)
        os.environ["MOD_SIGNING_KEY"] = "not a key"
        self.addCleanup(os.environ.pop, "MOD_SIGNING_KEY", None)
        status, _, err = self.run_tool("sign", self.out)
        self.assertEqual(status, 1)
        self.assertIn("is not one", err)
        self.assertNotIn("not a key", err)  # what is in it is never said

    @unittest.skipIf(NO_OPENSSL, NO_OPENSSL)
    def test_sign_and_verify(self):
        key = self.key()
        self.run_tool("make", self.out)
        self.assertEqual(self.run_tool("sign", self.out, "--key", key), (0, "", ""))
        self.assertEqual(len(base64.b64decode(self.read("mod.json.sig"))), 64)
        self.assertEqual(self.run_tool("verify", self.out), (0, "", ""))
        by_file = self.read("mod.json.sig")
        with open(key) as f:
            os.environ["MOD_SIGNING_KEY"] = f.read()
        self.addCleanup(os.environ.pop, "MOD_SIGNING_KEY", None)
        self.assertEqual(self.run_tool("sign", self.out), (0, "", ""))
        self.assertEqual(self.read("mod.json.sig"), by_file)

    @unittest.skipIf(NO_OPENSSL, NO_OPENSSL)
    def test_verify_refuses(self):
        key = self.key()
        self.run_tool("make", self.out)
        self.run_tool("sign", self.out, "--key", key)
        manifest = self.read("mod.json")
        self.write(self.names[0], b"file X")  # another file, as long
        self.assertIn("is not of these files", self.run_tool("verify", self.out)[2])
        self.write(self.names[0], b"file 0")
        self.write("mod.json", manifest.replace(b"file", b"File", 1))
        self.assertIn("not signed with this mod's key", self.run_tool("verify", self.out)[2])
        self.write("mod.json", manifest)
        self.write("mod.json.sig", b"AAAA\n")
        self.assertIn("is not one", self.run_tool("verify", self.out)[2])
        os.unlink(os.path.join(self.out, "mod.json.sig"))
        self.assertEqual(self.run_tool("verify", self.out)[0], 1)

    @unittest.skipIf(NO_OPENSSL, NO_OPENSSL)
    def test_only_the_mod_json_of_the_files_is_signed(self):
        def refused():
            self.assertIn("make it again", self.run_tool("sign", self.out, "--key", key)[2])
            self.assertFalse(os.path.exists(os.path.join(self.out, "mod.json.sig")))  # none left to upload

        key = self.key()
        self.run_tool("make", self.out)
        self.assertEqual(self.run_tool("sign", self.out, "--key", key)[0], 0)
        self.write(self.names[0], b"file X")
        refused()
        self.write(self.names[0], b"file 0")
        manifest = json.loads(self.read("mod.json"))
        self.write("mod.json", json.dumps(dict(manifest, files=[])).encode())
        refused()
        self.write("mod.json", json.dumps(manifest).encode())
        changed = [dict(f, needs={"mac": "9.9.9", "learn-play": "9.9.9"}) for f in self.listed["files"]]
        self.trust(self.now["public_key"], files=changed)  # files.json changed after make
        refused()

    def test_a_release_from_before_install_gets_none(self):
        for version in (self.listed["after"], "0.0.9"):
            self.version = version
            status, _, err = self.run_tool("make", self.out)
            self.assertEqual(status, 1)
            self.assertIn("no --install", err)
            self.assertFalse(os.path.exists(os.path.join(self.out, "mod.json")))

    @unittest.skipIf(NO_OPENSSL, NO_OPENSSL)
    def test_another_key_signs_nothing(self):
        self.key()
        other = self.key("other.key", trusted=False)
        self.run_tool("make", self.out)
        status, _, err = self.run_tool("sign", self.out, "--key", other)
        self.assertEqual(status, 1)
        self.assertIn("is not the one", err)
        self.assertFalse(os.path.exists(os.path.join(self.out, "mod.json.sig")))

    @unittest.skipIf(NO_OPENSSL, NO_OPENSSL)
    def test_a_key_is_never_written_over(self):
        key = self.key(trusted=False)
        self.assertEqual(os.stat(key).st_mode & 0o777, 0o600)
        with open(key) as f:
            before = f.read()
        status, out, _ = self.run_tool("keygen", key)
        self.assertEqual((status, out), (1, ""))
        with open(key) as f:
            self.assertEqual(f.read(), before)


if __name__ == "__main__":
    unittest.main()
