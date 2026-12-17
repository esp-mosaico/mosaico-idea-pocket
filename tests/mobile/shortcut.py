#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Offline macOS check of the signed share action embedded in Pocket."""
from pathlib import Path
import plistlib
import runpy
import subprocess
import tempfile


def run(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE).stdout


src = Path(__file__).resolve().parents[2] / "tools/pocket_link/shortcuts"
expected = runpy.run_path(str(src / "build.py"))["workflow"]()
signed = src / (expected.pop("WFWorkflowName") + ".shortcut")
data = signed.read_bytes()
assert data[:8] == b"AEA1\0\0\0\0"
metadata = plistlib.loads(data[12:12 + int.from_bytes(data[8:12], "little")])
leaf, ca, _ = metadata["SigningCertificateChain"]
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    cert, issuer, pub = base / "leaf.der", base / "issuer.der", base / "public.pem"
    cert.write_bytes(leaf)
    issuer.write_bytes(ca)
    # Trust the system root store, never a root supplied by the file.
    run("security", "verify-cert", "-L", "-p", "basic", "-c", cert, "-c", issuer)
    pub.write_bytes(run("openssl", "x509", "-in", cert, "-inform", "der", "-pubkey", "-noout"))
    archive = base / "workflow.aar"
    run("aea", "decrypt", "-sign-pub", pub, "-i", signed, "-o", archive)
    assert run("aa", "list", "-i", archive).strip() == b"Shortcut.wflow"
    run("aa", "extract", "-i", archive, "-d", base / "contents")
    actual = plistlib.loads((base / "contents/Shortcut.wflow").read_bytes())

# Apple's signer moves the name to the filename and stamps its client version.
for item in actual, expected:
    del item["WFWorkflowClientVersion"]
assert actual == expected, "Signed shortcut is out of date"
print("Shortcut certificate, signature and action list verified")
