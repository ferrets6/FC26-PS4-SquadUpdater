"""Self-check of the PS4 update flow against a fake console:  python test_ps4.py"""
import json
import os
import posixpath
import struct
import tempfile

import app
import main as m
import ps4 as p

HEAD = b"\x05\0\0\0" + bytes(1081) + b"SaveType_Squads\0" + b"CRC!" + bytes(32)


def make_db(teams, kits):
    """Minimal squad DB with the teams and kits tables."""
    def table(fields, rows):
        size = len(rows[0])
        return (bytes(4) + struct.pack("<I", size) + bytes(10) + struct.pack("<H", len(rows)) + bytes(4)
                + bytes([len(fields)]) + bytes(11) + b"".join(struct.pack("<II4sI", *f) for f in fields)
                + b"".join(rows))
    first  = table([(3, 0, b"mCXg", 32), (0, 32, b"AUsv", 96)],
                   [struct.pack("<I12s", i, name.encode()) for i, name in teams.items()])
    second = table([(3, 0, b"qljg", 18), (3, 18, b"MlXB", 5)],
                   [struct.pack("<I", team | kind << 18) for team, kind in kits])
    db = (m.T3DB + bytes(4) + (100).to_bytes(4, "little") + bytes(4) + struct.pack("<I", 2) + bytes(4)
          + b"lyxL" + bytes(4) + b"GdtI" + struct.pack("<I", len(first)) + bytes(4) + first + second)
    return db.ljust(400, b"\0")   # real DBs of a game all have the same size


DB   = make_db({1: "Roma", 2: "Köln"}, [(1, 0), (2, 0)])
OLD, NEW = HEAD + DB, make_db({1: "Roma", 2: "Köln"}, [(1, 0), (1, 3)])
MORE = make_db({1: "Roma", 2: "Köln", 3: "Curaçao"}, [(1, 0), (2, 1), (3, 0)])
PATH = "/user/home/1/savedata/CUSA57220/sdimg_Squads1"
GAME = {"name": "FC 27", "titleId": "CUSA57220",
        "patches": [{"version": "1.12", "date": "2026-12-09"}, {"version": "1.10", "date": "2026-11-20"}],
        "squads": [{"schema": m.db_schema(DB)}]}


def crypt(data):
    return bytes(b ^ 0x5A for b in data)


class Fake(p.Console):
    def __init__(self, cecie=True, running=False, corrupt=False, loader=False):
        self.loader = loader
        self.ip, self.up, self.running, self.corrupt = "fake", cecie, running, corrupt
        self.files = {PATH: crypt(OLD), PATH.replace("sdimg_", "") + ".bin": b"key"}

    def ls(self, path):
        return [("CUSA57220_000", True)] if self.running and path == "/mnt/sandbox" else []

    def get(self, path): return self.files[path]
    def mkdir(self, path): pass
    def clean(self, path=p.WORK_DIR): pass

    def put(self, path, data):
        assert path != PATH, "the PS4 refuses saves replaced over FTP"
        self.files[path] = data

    def notify(self, message):
        self.shown = message

    def quit(self):
        self.up = False

    def send_payload(self):
        if not self.loader:
            raise OSError("refused")
        self.up = True

    def cecie(self, request, **a):
        if not self.up:
            raise OSError("refused")
        save = posixpath.normpath("/data/" + a.get("saveName", ""))
        if request == "rtDumpSave":
            self.files[a["targetFolder"] + "/DATA"] = crypt(self.files[save])
        elif request == "rtUpdateSave":
            data = self.files[a["sourceFolder"] + "/DATA"]
            if self.corrupt:
                self.corrupt, data = False, data[:10]
            self.files[save] = crypt(data)


def run(ps4, db=NEW, confirm=None):
    with open("squads", "wb") as f:
        f.write(bytes(m.SQUADS_HEADER_SIZE) + db)
    save = dict(game=GAME, folder=os.path.dirname(PATH), name="Squads1", uid="1")
    m.BACKUP_DIR = tempfile.mkdtemp(dir=".")
    return p.update(ps4, save, lambda: "squads", confirm)


with tempfile.TemporaryDirectory() as tmp:
    home = os.getcwd()
    os.chdir(tmp)
    try:
        ok = Fake()
        assert run(ok) and "installed" in ok.shown and not ok.up
        assert crypt(ok.files[PATH]) == HEAD.replace(b"CRC!", bytes(4)) + NEW

        for ps4 in (Fake(cecie=False), Fake(running=True)):
            assert not run(ps4) and crypt(ps4.files[PATH]) == OLD

        started = Fake(cecie=False, loader=True)   # the payload is sent when Cecie does not answer
        assert run(started) and crypt(started.files[PATH]).endswith(NEW)
        same = Fake()   # squads already installed: nothing is written
        assert not run(same, DB) and "nothing" in same.shown and crypt(same.files[PATH]) == OLD

        other_game = Fake()
        assert not run(other_game, NEW[:8] + b"\x01" + NEW[9:]) and crypt(other_game.files[PATH]) == OLD

        asked, more = [], Fake(loader=True)
        assert not run(more, MORE, lambda teams: asked.append(teams)) and crypt(more.files[PATH]) == OLD
        assert asked == [["Curaçao"]]
        assert run(more, MORE, lambda teams: True) and crypt(more.files[PATH]).endswith(MORE)

        broken = Fake(corrupt=True)
        try:
            run(broken)
            raise AssertionError("a bad copy must be reported")
        except OSError:
            assert crypt(broken.files[PATH]) == OLD   # original restored
    finally:
        os.chdir(home)

assert open(p.PAYLOAD, "rb").read(4) == b"\x7fELF"
# The payload has its own list of games
with open(m.SQUADS_JSON, encoding="utf-8") as f, open("ps4-app/engine/main.c", encoding="utf-8") as source:
    source = source.read()
    for game in json.load(f).values():
        assert game["titleId"] in source and game["contentUrl"] in source, game["name"]
assert m.new_content(DB, MORE) == (["Curaçao"], 1)   # the kit of a new team is not counted
assert m.new_content(MORE, DB) == ([], 1)
assert app.parse_link("fcsquads://install?game=fc27&squads=598") == ("fc27", 598)
assert app.parse_link("fcsquads://install?game=fc27") == ("fc27", None)
assert app.parse_link("fcsquads://x?game=../a&squads=1;calc") == (None, None)
assert app.parse_link("") == (None, None)
assert m.detect_game(OLD, {"fc27": GAME}) is GAME
assert m.game_version_at(GAME, "2026-12-15") == "1.12"
assert m.game_version_at(GAME, "2026-12-01") == "1.10"
assert m.game_version_at(GAME, "2026-11-03") is None
# EA's latest squads come first, whether or not they are archived already
archive = [dict(loc=f"x/squads_{d}_{n}_1_9.bin", date=f"{d[:4]}-{d[4:6]}-{d[6:]}", number=n) for d, n in (("20261215", 598), ("20261103", 590))]
real = m.latest_squad_loc
for latest, numbers in (("x/squads_20261215_598_1_9.bin", [598, 590]), ("x/squads_20261222_601_1_9.bin", [601, 598, 590])):
    m.latest_squad_loc = lambda game: latest
    assert [c["number"] for c in app.squads_choices({**GAME, "squads": archive})] == numbers
m.latest_squad_loc = real
print("ok")
