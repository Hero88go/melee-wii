"""Create a RiftWii schema 1 listing from the published Melee archive."""
import hashlib
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET
import zipfile


def listing(path):
    with zipfile.ZipFile(path) as archive:
        meta = ET.fromstring(archive.read("apps/melee-unlocked/meta.xml"))
        version = meta.findtext("version")
        date = meta.findtext("release_date")
        date = f"{date[:4]}-{date[4:6]}-{date[6:8]}"
        if path.name != f"melee-wii-v{version}.zip":
            raise ValueError("wrong archive version")
        entries = [i for i in archive.infolist() if not i.is_dir()]
        for i in entries:
            if i.filename.lower().endswith((".iso", ".gcm", ".raw", ".ini", ".json", "test_dev_tag.txt", "input.txt")):
                raise ValueError("unexpected user or test data")
        site = "https://melee-wii-yougame.pages.dev/"
        app = dict(id="melee-unlocked", name=meta.findtext("name"), author=meta.findtext("coder"),
                   version=version, released=date, category="games",
                   description="Melee Unlocked with YouGame and Slippi Online. Requires your own NTSC 1.02 Melee ISO in /apps/melee-unlocked/game.iso or /games/melee.iso.",
                   page=site, platforms=["wii"], controllers=["gamecube", "classic"],
                   download=dict(url=site + "releases/" + path.name, format="zip",
                                 size=path.stat().st_size, sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                                 files=len(entries), unpacked_size=sum(i.file_size for i in entries)),
                   install=[{"from":"apps/melee-unlocked/", "to":"apps/melee-unlocked/"}])
        return dict(schema=1, generated=date, apps=[app])


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(json.dumps(listing(Path(sys.argv[1])), indent=2) + "\n", encoding="utf-8")
