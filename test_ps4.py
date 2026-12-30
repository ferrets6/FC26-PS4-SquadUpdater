"""Self-check of the PS4 update flow against a fake console:  python test_ps4.py"""
import os
import tempfile

import main as m
import ps4 as p

HEAD = b"\x05\0\0\0" + bytes(1081) + b"SaveType_Squads\0" + b"CRC!" + bytes(32)
DB   = m.T3DB + bytes(4) + (100).to_bytes(4, "little") + bytes(4) + (81).to_bytes(4, "little")
OLD, NEW = HEAD + DB + b"old" * 50, DB + b"new" * 50
PATH = "/user/home/1/savedata/CUSA57220/sdimg_Squads1"
GAME = {"name": "FC 27", "titleId": "CUSA57220",
        "patches": [{"version": "1.12", "date": "2026-12-09"}, {"version": "1.10", "date": "2026-11-20"}],
        "squads": [{"schema": m.db_schema(DB)}]}


def crypt(data):
    return bytes(b ^ 0x5A for b in data)


class Fake(p.Console):
    def __init__(self, cecie=True, running=False, corrupt=False):
        self.ip, self.up, self.running, self.corrupt = "fake", cecie, running, corrupt
        self.files = {PATH: crypt(OLD), PATH.replace("sdimg_", "") + ".bin": b"key"}

    def ls(self, path):
        return [("CUSA57220_000", True)] if self.running and path == "/mnt/sandbox" else []

    def get(self, path): return self.files[path]
    def mkdir(self, path): pass
    def clean(self, path=p.WORK_DIR): pass

    def put(self, path, data):
        if path == PATH and self.corrupt:
            self.corrupt, data = False, data[:10]
        self.files[path] = data

    def cecie(self, request, **a):
        if not self.up:
            raise OSError("refused")
        if request == "rtDumpSave":
            self.files[a["targetFolder"] + "/DATA"] = crypt(self.files["/data/" + a["saveName"]])
        elif request == "rtUpdateSave":
            self.files["/data/" + a["saveName"]] = crypt(self.files[a["sourceFolder"] + "/DATA"])


def run(ps4, db=NEW):
    with open("squads", "wb") as f:
        f.write(bytes(m.SQUADS_HEADER_SIZE) + db)
    save = dict(game=GAME, folder=os.path.dirname(PATH), name="Squads1", uid="1")
    m.BACKUP_DIR = tempfile.mkdtemp(dir=".")
    return p.update(ps4, save, lambda: "squads")


with tempfile.TemporaryDirectory() as tmp:
    home = os.getcwd()
    os.chdir(tmp)
    try:
        ok = Fake()
        assert run(ok)
        assert crypt(ok.files[PATH]) == HEAD.replace(b"CRC!", bytes(4)) + NEW

        for ps4 in (Fake(cecie=False), Fake(running=True)):
            assert not run(ps4) and crypt(ps4.files[PATH]) == OLD

        other_game = Fake()
        assert not run(other_game, NEW[:8] + b"\x01" + NEW[9:]) and crypt(other_game.files[PATH]) == OLD

        broken = Fake(corrupt=True)
        try:
            run(broken)
            raise AssertionError("a bad copy must be reported")
        except OSError:
            assert crypt(broken.files[PATH]) == OLD   # original restored
    finally:
        os.chdir(home)

assert m.detect_game(OLD, {"fc27": GAME}) is GAME
assert m.game_version_at(GAME, "2026-12-15") == "1.12"
assert m.game_version_at(GAME, "2026-12-01") == "1.10"
assert m.game_version_at(GAME, "2026-11-03") is None
print("ok")
