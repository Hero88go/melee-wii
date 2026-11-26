"""The Wii build's toolchain lock: wii/toolchain/wii.lock.json and the file lists beside it (wii/docs/toolchain.md).

What wii/tools/setup_toolchain.py installs, and what its --check compares an install with. Every file the Wii build
can use from devkitPro is listed with its sha256, mode and package in wii/toolchain/devkitpro-wii.<arch>.files
('<sha256 or @symlink target>\t<mode>\t<package>\t<path under the devkitPro root>'), and the lock holds that list's
own sha256. Standard library only.
"""

import hashlib
import json
import os
import platform
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOCK = ROOT / 'wii/toolchain/wii.lock.json'
DEFAULT_PREFIX = Path('/opt/devkitpro-libogc-3.1.0')  # the "wii" preset's DEVKITPRO (CMakePresets.json)
STAMP = '.melee-wii-toolchain.json'  # in an install made by setup_toolchain.py
PARTIAL = '.melee-wii-toolchain.partial'  # while setup_toolchain.py is installing


def load(path=LOCK):
    return json.loads(Path(path).read_text())


def host_arch():
    m = platform.machine().lower()
    return {'amd64': 'x86_64', 'x64': 'x86_64', 'arm64': 'aarch64'}.get(m, m)


def sha256_file(path, chunk=1 << 20):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while True:
            b = f.read(chunk)
            if not b:
                return h.hexdigest()
            h.update(b)


def read_manifest(lock, arch):
    """[(digest or '@target', mode, package, path)], after checking the list against the lock's sha256 for it"""
    ent = lock['devkitpro']['platforms'].get(arch)
    if not ent:
        raise SystemExit(f'wii/toolchain/wii.lock.json pins devkitPro for {", ".join(lock["devkitpro"]["platforms"])}, '
                         f'not {arch}')
    p = ROOT / ent['files']
    got = sha256_file(p)
    if got != ent['files_sha256']:
        raise SystemExit(f'{p}: sha256 {got}, the lock says {ent["files_sha256"]} (edited by hand? '
                         'setup_toolchain.py --relock writes both)')
    out = []
    for line in p.read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        digest, mode, pkg, path = line.split('\t')
        out.append((digest, int(mode, 8), pkg, path))
    return out


def check_entry(root, digest, mode, path):
    """None when the file at root/path is the locked one, else what is wrong with it"""
    p = Path(root) / path
    if digest.startswith('@'):
        if not p.is_symlink():
            return 'missing' if not p.exists() else 'not a symlink'
        t = os.readlink(p)
        return None if t == digest[1:] else f'symlink to {t}, locked {digest[1:]}'
    if not p.exists() or p.is_dir():
        return 'missing'
    try:
        if sha256_file(p) != digest:
            return 'differs'
    except OSError as e:
        return f'unreadable ({e.strerror})'
    if (mode & 0o111) and not os.access(p, os.X_OK):
        return 'not executable'
    return None


def check_tree(root, entries):
    """{package: {'files': n, 'bad': [(path, what)]}} for the manifest's entries under root"""
    res = {}
    for digest, mode, pkg, path in entries:
        r = res.setdefault(pkg, {'files': 0, 'bad': []})
        r['files'] += 1
        what = check_entry(root, digest, mode, path)
        if what:
            r['bad'].append((path, what))
    return res


# --- probes of the installed tools, for the report ---------------------------------------------------------------

def run_out(args):
    try:
        r = subprocess.run(args, capture_output=True, text=True, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return None
    return (r.stdout or r.stderr).strip() if r.returncode == 0 else None


def gcc_version(root):
    return run_out([str(Path(root) / 'devkitPPC/bin/powerpc-eabi-gcc'), '-dumpfullversion'])


def libogc_version(root):
    p = Path(root) / 'libogc/include/ogc/libversion.h'
    if not p.exists():
        return None
    m = re.search(r"_V_STRING\s+\"libOGC Release 'v?([^']+)'", p.read_text(errors='replace'))
    return m.group(1) if m else None
