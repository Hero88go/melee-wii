#!/usr/bin/env python3
"""Makes the release zip of Melee Unlocked: the files to put on the SD card
(or the USB drive the Homebrew Channel starts it from).

    cmake --build --preset wii                                   # build/wii/melee.dol
    python3 wii/tools/make_release.py --iso Melee.iso            # build/release/melee-wii-v1.1.1.zip

The zip mirrors the drive (extract it onto its top):

    apps/melee-unlocked/                         the app (Homebrew Channel): boot.dol, meta.xml, icon.png
    apps/melee-unlocked/slippi/netplay.gct       Slippi's online code (as Slippi Dolphin runs it)
    apps/melee-unlocked/slippi/files/            Slippi's own menu files
    apps/melee-unlocked/slippi/patches/*.diff    Slippi's patches for Melee's menu files, applied on
                                        the Wii to the player's disc (the launcher,
                                        wii/src/launcher/files.c); nothing of Melee's is shipped
    apps/melee-unlocked/slippi/patches/manifest.txt
                                        what each file must be (size, CRC-32): the patches
                                        carry no checksums of their own
    apps/melee-unlocked/codes/                   for the player's own Gecko codes (GALE01.gct)
    Copy my Slippi account (Melee Unlocked).bat  copies a browser or Launcher login
                                        (apps/melee-unlocked/slippi/copy-account.ps1)

Slippi's files come from Project Slippi's GitHub (pinned in
wii/tools/slippi_files.py). --iso is your own NTSC 1.02 disc: the manifest
needs the patched files' sizes and CRC-32s, and only those are kept. The
version is wii/src/launcher.h's MELEE_WII_VERSION.
"""
import argparse
import datetime
import hashlib
import re
import subprocess
import sys
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'wii/tools'))
import slippi_files  # noqa: E402

REL = ROOT / 'wii/release'

README = """Melee Unlocked {version}
========================

Super Smash Bros. Melee (NTSC 1.02), decompiled and running natively on the
Wii, with YouGame Online (Ranked, Unranked and Direct, with Melee Unlocked
players on PC) and Slippi Online. Unofficial: NOT made by, affiliated with or
endorsed by Nintendo, Project Slippi or YouGame.

Step-by-step guide: https://melee-wii-yougame.pages.dev

You need: a Wii with the Homebrew Channel, your own NTSC 1.02 Melee disc image
(GALE01 revision 2, a plain .iso/.gcm), an internet connection set up in Wii
Settings, and an account for the service you choose. YouGame is free at
https://yougame.co. Slippi needs no desktop launcher (step 6).

1. Extract this zip onto the top of your Wii's SD card, so the card has
   apps/melee-unlocked/boot.dol (it adds apps/melee-unlocked and these two files; nothing else
   is changed). A FAT32 USB drive works in place of the SD card: Melee keeps
   its settings, saves and Slippi account on the drive it was started from.
2. Put your disc image on the SD card or a USB drive as /apps/melee-unlocked/game.iso
   (or /games/melee.iso).
3. Start "Melee Unlocked" from the Homebrew Channel.
4. YouGame: choose "YouGame account" in the launcher. A code shows on the TV:
   on your phone or PC go to yougame.co/link, enter it and approve. The
   launcher then shows the account it plays as.
5. Choose "Online Play": YouGame's page (Ranked, Unranked...) opens; Z turns to
   Slippi's. The first start makes Slippi's menus from your disc (a minute).
6. Slippi only: open https://slippi.gg/online/enable in a browser, sign in
   and download user.json. Keep this file private. Save it directly to
   /apps/melee-unlocked/slippi/user.json on the SD card or USB drive before starting
   Melee. On Windows, "Copy my Slippi account (Melee Unlocked).bat" also lets you
   select your download or use Slippi Launcher. For a QR code, highlight
   Online Play in the launcher and tap Left or Right.

Melee is the game as your disc has it (in widescreen on a Wii set to 16:9);
Slippi's offline codes are in Settings, each off until you turn it on. On the
drive you start Melee from, Melee's saves go to /apps/melee-unlocked/card (Slippi's to
/apps/melee-unlocked/cardslippi), replays to /apps/melee-unlocked/slippi/replays, and your cheats
(offline) are /apps/melee-unlocked/codes/GALE01.gct.

To return to the Homebrew Channel: in the launcher, choose Exit (or press HOME
on a Wii Remote). During a game, hold HOME on a Wii Remote or its Classic
Controller for a second, or press the console's RESET button.
"""

NOTICE = """Melee Unlocked {version} - Slippi's files in this folder

netplay.gct, files/ and patches/*.diff are Project Slippi's, unchanged except
that netplay.gct leaves out Slippi Dolphin's music hooks and "Normal Lag
Reduction" (Dolphin-only), as a console needs:
  - netplay.gct: Slippi's online code (slippi-ssbm-asm, GPLv3), from
    https://github.com/project-slippi/Ishiiruka ({stable}, Data/Sys/GameSettings/GALE01r2.ini)
  - files/, patches/: Slippi Dolphin's game files and patches (GPLv2+), from
    https://github.com/project-slippi/dolphin ({release}, Data/Sys/GameFiles/GALE01/)
  - patches/GameSetup_gui.dat.diff, patches/SlippiCSS_gui.dat.diff: Slippi's
    files of those names, which refer to art on your disc instead of holding
    it, made into patches against the disc files they refer to (every byte
    from the disc is copied from your disc, as Slippi Dolphin fills them in)
The launcher applies the patches on the Wii to your own Melee disc; no Melee
files are included.
"""

CODES = """Your own Gecko codes for Melee (NTSC 1.02), offline: put them here as
GALE01.gct (the same file Nintendont and Dolphin use), and turn on
Settings > Cheats in the launcher. They are not used in Slippi Online.
"""


def crlf(text):
    return text.replace('\r\n', '\n').replace('\n', '\r\n').encode('utf-8')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--iso', required=True, help="your NTSC 1.02 Melee disc (only the patched files' CRC-32s are kept)")
    ap.add_argument('--dol', default=str(ROOT / 'build/wii/melee.dol'))
    ap.add_argument('--out', default=str(ROOT / 'build/release'))
    args = ap.parse_args()

    m = re.search(r'#define MELEE_WII_VERSION "([^"]+)"', (ROOT / 'wii/src/launcher.h').read_text())
    v = m.group(1)
    dol = Path(args.dol)
    if not dol.is_file():
        sys.exit(f'{dol} is missing: build it first (cmake --build --preset wii)')

    meta = (REL / 'apps/melee-unlocked/meta.xml').read_text(encoding='utf-8')
    meta = re.sub(r'<version>[^<]*</version>', f'<version>{v}</version>', meta)
    meta = meta.replace('<release_date></release_date>',
                        f'<release_date>{datetime.date.today():%Y%m%d}000000</release_date>')

    # Slippi's files, and what the patched ones must come out as.
    ini = slippi_files.fetch(slippi_files.CODESET[0], slippi_files.CODESET[1],
                             slippi_files.CACHE / 'GALE01r2-stable.ini', slippi_files.STABLE_RAW).decode('utf-8')
    gct, _, _ = slippi_files.build_gct(ini)
    disc = slippi_files.open_disc(args.iso)
    slippi = 'apps/melee-unlocked/slippi'
    shipped, manifest = {}, [f'# Melee Unlocked {v}: what each file must be (kind, path in {slippi}/, size, CRC-32).',
                             '# "patch": made on the Wii from the disc with patches/<name>.diff; "copy": shipped;',
                             '# "link": made with patches/<name>.diff from the disc files listed (one after the other).']
    manifest.append(f'copy netplay.gct {len(gct)} {zlib.crc32(gct):08x}')
    shipped[f'{slippi}/netplay.gct'] = gct
    for name, sha in slippi_files.GAME_FILES.items():
        data = slippi_files.fetch(f'GameFiles/GALE01/{name}', sha, slippi_files.CACHE / 'GameFiles' / name)
        if name.endswith('.diff'):
            target = name[:-5]
            made = slippi_files.decode(disc.file(target), data)
            manifest.append(f'patch files/{target} {len(made)} {zlib.crc32(made):08x}')
            shipped[f'{slippi}/patches/{name}'] = data
        else:
            manifest.append(f'copy files/{name} {len(data)} {zlib.crc32(data):08x}')
            shipped[f'{slippi}/files/{name}'] = data
    for name, sha in slippi_files.LINKED_FILES.items():
        linked = slippi_files.fetch(f'GameFiles/GALE01/{name}', sha, slippi_files.CACHE / 'GameFiles' / name)
        made, sources, delta = slippi_files.hsd_link.make_patch(linked, disc.file)
        source = b''.join(disc.file(n) for n in sources)
        assert slippi_files.decode(source, delta) == made
        manifest.append(f'link files/{name} {len(made)} {zlib.crc32(made):08x} {"+".join(sources)}')
        shipped[f'{slippi}/patches/{name}.diff'] = delta
    shipped[f'{slippi}/patches/manifest.txt'] = ('\n'.join(manifest) + '\n').encode()

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    out = out_dir / f'melee-wii-v{v}.zip'
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('apps/melee-unlocked/boot.dol', dol.read_bytes())
        z.writestr('apps/melee-unlocked/meta.xml', meta)
        z.writestr('apps/melee-unlocked/icon.png', (REL / 'apps/melee-unlocked/icon.png').read_bytes())
        # the launcher's pictures (MU's mark, Bailey): read from the card, freed before the game (MEM2)
        for art in sorted((REL / 'apps/melee-unlocked/art').glob('*.bin')):
            z.writestr(f'apps/melee-unlocked/art/{art.name}', art.read_bytes())
        z.writestr('apps/melee-unlocked/codes/README.txt', crlf(CODES))
        for path, data in shipped.items():
            z.writestr(path, data)
        for name in ('copy-account.ps1', 'PUT user.json HERE.txt'):
            z.writestr(f'{slippi}/{name}', crlf((REL / slippi / name).read_text(encoding='utf-8')))
        z.writestr(f'{slippi}/NOTICE.txt', crlf(NOTICE.format(version=v, stable=slippi_files.STABLE_RAW.split('/')[-3],
                                                                release=slippi_files.RELEASE)))
        bat = 'Copy my Slippi account (Melee Unlocked).bat'
        z.writestr(bat, crlf((REL / bat).read_text(encoding='utf-8')))
        z.writestr('Melee Unlocked README.txt', crlf(README.format(version=v)))
    rev = subprocess.run(['git', 'rev-parse', '--short', 'HEAD'], cwd=ROOT, capture_output=True, text=True).stdout.strip()
    print(f'{out} ({out.stat().st_size // 1024} KB)\n'
          f'  zip sha256 {hashlib.sha256(out.read_bytes()).hexdigest()}\n'
          f'  boot.dol sha256 {hashlib.sha256(dol.read_bytes()).hexdigest()}\n'
          f'  source: {rev}')


if __name__ == '__main__':
    main()
