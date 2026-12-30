"""Record every PS4 squad release in web/public/squads.json (run daily).

EA's manifest only lists the latest squads, but older files stay on its CDN:
remembering their paths is enough to offer them later.

  python archive.py              check for new squads and game patches
  python archive.py fc26 <loc>   add an older squad file by its CDN path
"""
import hashlib
import hmac
import json
import os
import re
import sys
import tempfile
import urllib.request
import xml.etree.ElementTree as ET
from email.utils import parsedate_to_datetime

import main as m

# Public key every PS4 patch checker uses to build Sony's update-manifest URL
SONY_KEY = bytes.fromhex("AD62E37F905E06BC19593142281C112CEC0E7EC3E97EFDCAEFCDBAAFA6378D84")


def current_patch(title_id):
    """Latest PS4 patch of a title, as {"version": "1.12", "date": "2026-12-09"}."""
    digest = hmac.new(SONY_KEY, f"np_{title_id}".encode(), hashlib.sha256).hexdigest()
    url = f"https://gs-sec.ww.np.dl.playstation.net/plo/np/{title_id}/{digest}/{title_id}-ver.xml"
    package = ET.fromstring(m.fetch(url)).find(".//package")
    req = urllib.request.Request(package.get("manifest_url"), method="HEAD")
    with urllib.request.urlopen(req, timeout=60) as res:
        date = parsedate_to_datetime(res.headers["Last-Modified"]).date().isoformat()
    major, minor = package.get("version").split(".")
    return {"version": f"{int(major)}.{minor}", "date": date}


def fetch_db(game, loc):
    """Download a squad file and return its decompressed DB."""
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "squads.bin")
        m.download(path, game["contentUrl"] + loc)
        return m.unpack(path)[0]


def compare_squads(game):
    """Record what each release adds to the previous one, where still unknown."""
    dbs = {}
    for new, old in zip(game["squads"], game["squads"][1:]):
        if new.get("previous") == old["number"]:
            continue
        for s in (new, old):
            if s["loc"] not in dbs:
                dbs[s["loc"]] = fetch_db(game, s["loc"])
        new["newTeams"], new["newKits"] = m.new_content(dbs[old["loc"]], dbs[new["loc"]])
        new["previous"] = old["number"]


def add_squad(game, loc):
    """Add a squad file to the game's list. Returns False if already known."""
    if any(s["loc"] == loc for s in game["squads"]):
        return False
    date, number = re.search(r"/squads_(\d{8})_(\d+)_", loc).groups()
    game["squads"].append({
        "date":   f"{date[:4]}-{date[4:6]}-{date[6:]}",
        "number": int(number),
        "loc":    loc,
        "schema": m.db_schema(fetch_db(game, loc)),
    })
    game["squads"].sort(key=lambda s: s["number"], reverse=True)
    return True


def main():
    with open(m.SQUADS_JSON, encoding="utf-8") as f:
        games = json.load(f)
    failed = False

    if len(sys.argv) == 3:
        add_squad(games[sys.argv[1]], sys.argv[2])
        compare_squads(games[sys.argv[1]])
    else:
        for game in games.values():
            # One source being down must not stop the others from being recorded
            try:
                if add_squad(game, m.latest_squad_loc(game)):
                    print(f"{game['name']}: new squads {game['squads'][0]['date']}")
                compare_squads(game)
            except Exception as e:
                failed = True
                print(f"{game['name']}: squads check failed: {e!r}")
            try:
                patch = current_patch(game["titleId"])
                if all(p["version"] != patch["version"] for p in game["patches"]):
                    game["patches"].insert(0, patch)
                    print(f"{game['name']}: new game version {patch['version']}")
            except Exception as e:
                failed = True
                print(f"{game['name']}: patch check failed: {e!r}")

    with open(m.SQUADS_JSON, "w", encoding="utf-8", newline="\n") as f:
        json.dump(games, f, indent=2, ensure_ascii=False)
        f.write("\n")
    return failed


if __name__ == "__main__":
    sys.exit(main())
