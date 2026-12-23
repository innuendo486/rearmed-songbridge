#!/usr/bin/env python3
"""A release's mod.json and its signature, which RS Re-ARMed's installer reads before it downloads or opens anything of
the release: the version, and of each app's download its name, size and SHA-256, the system it is for and the oldest RS
Re-ARMed it works with.

    release/mod_json.py make DIR              DIR/mod.json, of the release's files in DIR (what files.json lists)
    release/mod_json.py sign DIR [--key FILE] DIR/mod.json.sig, with the private key in FILE, else in $MOD_SIGNING_KEY
    release/mod_json.py verify DIR            the signature is files.json's key's, and mod.json is of the files in DIR
    release/mod_json.py keygen FILE           a new private key in FILE (never over one there); prints its public key

The signature is Ed25519, over mod.json's bytes. Keys and signatures are base64, one line, as RS Re-ARMed's own
(tools/release/sign.swift there). The public key is in files.json, and RS Re-ARMed's installer has to have the same. The
private key is in no commit, log or message: whoever has it can make a release that players' installers accept.

It needs OpenSSL 3 (macOS's own openssl is LibreSSL): $OPENSSL names it when it isn't the first found.
"""
import argparse
import base64
import binascii
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FORMAT = 1  # of mod.json: another number when an installer that reads this one would misread it
MANIFEST, SIGNATURE = "mod.json", "mod.json.sig"
# What comes before a raw key's 32 bytes in the DER of an Ed25519 private key (PKCS #8) and public key
PRIVATE_DER = bytes.fromhex("302e020100300506032b657004220420")
PUBLIC_DER = bytes.fromhex("302a300506032b6570032100")


class Failed(Exception):
    pass


def openssl():
    """The openssl of an OpenSSL 3 or later: Ed25519 over a file (pkeyutl -rawin) is from there."""
    named = os.environ.get("OPENSSL")
    for path in [named] if named else ["openssl", "/opt/homebrew/bin/openssl", "/opt/homebrew/opt/openssl@3/bin/openssl",
                                       "/usr/local/opt/openssl@3/bin/openssl"]:
        path = shutil.which(path)
        if not path:
            continue
        said = subprocess.run([path, "version"], capture_output=True, text=True).stdout
        m = re.match(r"OpenSSL (\d+)\.", said)
        if m and int(m.group(1)) >= 3:
            return path
    raise Failed("no OpenSSL 3 here: install it, or name its openssl in $OPENSSL")


def raw_key(text, what, length=32):
    try:
        raw = base64.b64decode(text.strip(), validate=True)
    except (binascii.Error, ValueError):
        raw = b""
    if len(raw) != length:
        raise Failed("%s is not one (base64 of %d bytes)" % (what, length))
    return raw


def run(args, what):
    done = subprocess.run(args, capture_output=True)
    if done.returncode != 0:
        raise Failed("%s: openssl failed (%s)" % (what, done.stderr.decode("utf-8", "replace").strip().split("\n")[0]))
    return done.stdout


class KeyFiles:
    """A folder of this user's alone for the keys openssl reads, gone at the end."""

    def __enter__(self):
        self.dir = tempfile.mkdtemp(prefix="mod-json-")  # (mode 700)
        return self

    def __exit__(self, *_):
        shutil.rmtree(self.dir, ignore_errors=True)

    def write(self, name, data):
        path = os.path.join(self.dir, name)
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        return path

    def private(self, raw):
        return self.write("private.der", PRIVATE_DER + raw)


def public_of(private):
    with KeyFiles() as keys:
        der = run([openssl(), "pkey", "-inform", "DER", "-in", keys.private(private), "-pubout", "-outform", "DER"],
                  "the public key")
    return der[-32:]


def signature_of(private, path):
    with KeyFiles() as keys:
        return run([openssl(), "pkeyutl", "-sign", "-keyform", "DER", "-inkey", keys.private(private), "-rawin",
                    "-in", path], "signing")


def is_signed(public, path, signature):
    with KeyFiles() as keys:
        args = [openssl(), "pkeyutl", "-verify", "-pubin", "-keyform", "DER",
                "-inkey", keys.write("public.der", PUBLIC_DER + public), "-rawin", "-in", path,
                "-sigfile", keys.write("signature", signature)]
        return subprocess.run(args, capture_output=True).returncode == 0


def read_json(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as e:
        raise Failed("%s: %s" % (path, e))


def release():
    """What a release has (files.json), and its version (VERSION)."""
    with open(os.path.join(HERE, "..", "VERSION"), encoding="utf-8") as f:
        version = f.read().strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise Failed("VERSION is %r, not X.Y.Z" % version)
    return read_json(os.path.join(HERE, "files.json")), version


def numbers(version):
    return [int(n) for n in version.split(".")]


def size_and_sha256(path):
    digest, size = hashlib.sha256(), 0
    try:
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                digest.update(block)
                size += len(block)
    except OSError as e:
        raise Failed("%s: %s" % (path, e.strerror))
    if not size:
        raise Failed("%s is empty" % path)
    return size, digest.hexdigest()


def listing(folder):
    """The mod.json of the release's files in FOLDER."""
    listed, version = release()
    # The installer runs the app with --install, and one from before it had that would open its window instead
    if numbers(version) <= numbers(listed["after"]):
        raise Failed("version %s's app has no --install: only a release after %s gets a mod.json" % (version, listed["after"]))
    files = []
    for entry in listed["files"]:
        name = entry["name"].replace("{version}", version)
        size, sha256 = size_and_sha256(os.path.join(folder, name))
        files.append(dict(entry, name=name, size=size, sha256=sha256))
    return {"format": FORMAT, "mod": listed["mod"], "version": version, "files": files}


def remove(path):
    if os.path.exists(path):
        os.unlink(path)


def make(folder):
    remove(os.path.join(folder, SIGNATURE))  # (it is of another mod.json)
    manifest = listing(folder)
    with open(os.path.join(folder, MANIFEST), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")


def check(folder):
    """mod.json is what make writes now: of these files, this version and files.json as it is."""
    if read_json(os.path.join(folder, MANIFEST)) != listing(folder):
        raise Failed("%s is not of these files, this VERSION and files.json: make it again" % MANIFEST)


def sign(folder, key_file=None):
    remove(os.path.join(folder, SIGNATURE))  # (so that a refusal leaves none to upload)
    if key_file:
        try:
            with open(key_file, encoding="utf-8") as f:
                text = f.read()
        except OSError as e:
            raise Failed("%s: %s" % (key_file, e.strerror))
    else:
        text = os.environ.get("MOD_SIGNING_KEY", "")
        if not text.strip():
            raise Failed("no signing key: --key FILE, or $MOD_SIGNING_KEY (on GitHub a secret of the environment release)")
    private = raw_key(text, "the signing key")
    public = raw_key(release()[0]["public_key"], "files.json's public_key")
    # a signature by another key is one no installer takes
    if public_of(private) != public:
        raise Failed("the signing key is not the one files.json's public_key is of")
    check(folder)
    signature = signature_of(private, os.path.join(folder, MANIFEST))
    if not is_signed(public, os.path.join(folder, MANIFEST), signature):
        raise Failed("the signature made is not good")
    with open(os.path.join(folder, SIGNATURE), "w", encoding="ascii") as f:
        f.write(base64.b64encode(signature).decode() + "\n")


def verify(folder):
    try:
        with open(os.path.join(folder, SIGNATURE), encoding="utf-8") as f:
            signature = raw_key(f.read(), SIGNATURE, 64)
    except (OSError, UnicodeDecodeError) as e:
        raise Failed("%s: %s" % (SIGNATURE, e))
    public = raw_key(release()[0]["public_key"], "files.json's public_key")
    if not is_signed(public, os.path.join(folder, MANIFEST), signature):
        raise Failed("%s is not signed with this mod's key" % MANIFEST)
    check(folder)


def keygen(path):
    private = os.urandom(32)  # (an Ed25519 private key is any 32 random bytes)
    public = public_of(private)
    try:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except OSError as e:
        raise Failed("%s: %s (a key that exists is never written over)" % (path, e.strerror))
    with os.fdopen(fd, "wb") as f:
        f.write(base64.b64encode(private) + b"\n")
    print(base64.b64encode(public).decode())


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("make", "sign", "verify"):
        commands.add_parser(name).add_argument("folder")
    commands.choices["sign"].add_argument("--key")
    commands.add_parser("keygen").add_argument("file")
    a = parser.parse_args(argv)
    try:
        if a.command == "make":
            make(a.folder)
        elif a.command == "sign":
            sign(a.folder, a.key)
        elif a.command == "verify":
            verify(a.folder)
        else:
            keygen(a.file)
    except Failed as e:
        print("mod_json: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
