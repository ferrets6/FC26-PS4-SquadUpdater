"""Windows app that updates the squads on a jailbroken PS4 (ui/index.html around ps4.py).

The web app opens it with a link: fcsquads://install?game=fc27&squads=598
The link only preselects the squads: nothing is written until "Install" is pressed.
"""
import functools
import json
import os
import re
import sys
import threading
from ftplib import all_errors
from urllib.parse import parse_qs, urlsplit

import main as m
import ps4

SCHEME   = "fcsquads"
PAGE     = os.path.join(os.path.dirname(os.path.abspath(__file__)), "ui", "index.html")
DATA_DIR = os.path.join(os.environ.get("LOCALAPPDATA", os.path.expanduser("~")), "FC Squad Updater")


def parse_link(link):
    """Return the (game id, squads number) of a link. Anything unexpected becomes None."""
    parts = urlsplit(link)
    if parts.scheme != SCHEME:
        return None, None
    query  = parse_qs(parts.query)
    game   = query.get("game", [""])[0]
    number = query.get("squads", [""])[0]
    return (game if re.fullmatch(r"fc\d\d", game) else None,
            int(number) if re.fullmatch(r"[0-9]{1,6}", number) else None)


def register_link(scheme=SCHEME):
    """Make Windows open our links with this program (current user only)."""
    import winreg
    root = rf"Software\Classes\{scheme}"
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, root) as key:
        winreg.SetValueEx(key, "", 0, winreg.REG_SZ, "URL:FC Squad Updater")
        winreg.SetValueEx(key, "URL Protocol", 0, winreg.REG_SZ, "")
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, rf"{root}\shell\open\command") as key:
        winreg.SetValueEx(key, "", 0, winreg.REG_SZ, f'"{sys.executable}" "%1"')


def squads_choices(game):
    """The squads to choose from, newest first: EA's latest, then the archived ones."""
    choices = [dict(loc=s["loc"], date=s["date"], number=s["number"], newTeams=s.get("newTeams", []))
               for s in game["squads"]]
    try:
        loc = m.latest_squad_loc(game)
    except (OSError, ValueError) as e:
        print(f"Could not ask EA for the latest squads: {e}")
    else:
        # squads_20261215_598_1_113284575.bin
        date, number = os.path.basename(loc).split("_")[1:3]
        known  = next((c for c in choices if c["loc"] == loc), None)
        latest = known or dict(loc=loc, date=f"{date[:4]}-{date[4:6]}-{date[6:]}", number=int(number), newTeams=[])
        choices = [latest] + [c for c in choices if c is not known]
    for c in choices:
        c["version"] = m.game_version_at(game, c["date"])
    return choices


def reports_errors(job):
    """Give the page an error message instead of an exception."""
    @functools.wraps(job)
    def run(*args):
        try:
            return job(*args)
        except (*all_errors, ValueError) as e:
            error = str(e)
        except Exception as e:
            error = f"Unexpected error: {e!r}"
        print(f"ERROR: {error}")
        return {"error": error}
    return run


class Api:
    """What ui/index.html can call. Every call runs in its own thread.
    Private names (_) are not exposed to the page."""

    def __init__(self, link=""):
        self._game_id, self._number = parse_link(link)
        self._window, self._games, self._saves, self._ip = None, {}, [], None
        self._installing, self._last = False, ""
        self._answer, self._answered = False, threading.Event()

    # Receives everything the other modules print
    def write(self, text):
        if text.strip():
            self._last = text.strip()
        self._call("log", text)

    def flush(self):
        pass

    def _call(self, function, text):
        self._window.evaluate_js(f"{function}({json.dumps(text)})")

    def _may_close(self):
        """The window stays open while the save is being written."""
        return not self._installing

    @reports_errors
    def find(self):
        self._games = m.load_games()
        return {"found": ps4.find_consoles()}

    @reports_errors
    def load_saves(self, ip):
        saves = ps4.find_saves(ps4.Console(ip), self._games)
        # Saves of the game asked by the link come first
        wanted = self._games.get(self._game_id)
        saves.sort(key=lambda s: s["game"] is not wanted)
        choices = {s["game"]["titleId"]: squads_choices(s["game"]) for s in saves}
        self._ip, self._saves = ip, saves
        shown = []
        for i, s in enumerate(saves):
            s["squads"] = choices[s["game"]["titleId"]]
            asked = [n for n, c in enumerate(s["squads"]) if s["game"] is wanted and c["number"] == self._number]
            date  = re.sub(r"\D", "", s["name"])   # Squads20261230145804, in UTC
            shown.append(dict(id=i, game=s["game"]["name"], user=s["user"], version=s["version"],
                              saved=f"{date[:4]}-{date[4:6]}-{date[6:8]}T{date[8:10]}:{date[10:12]}Z",
                              squads=s["squads"], selected=asked[0] if asked else 0))
        return {"saves": shown}

    @reports_errors
    def install(self, save_id, squads_id):
        if self._installing:
            return {"error": "Already installing."}
        self._installing, self._answer = True, None
        try:
            save = self._saves[save_id]
            loc  = save["squads"][squads_id]["loc"]
            print(f"Installing on {self._ip}...\n")
            # The FTP connection may have timed out while the window was open
            if ps4.update(ps4.Console(self._ip), save, lambda: m.download_squad_data(save["game"], loc), self._ask):
                return {"ok": True}
            return {"cancelled": self._answer is False, "error": self._last}
        finally:
            self._installing = False

    def _ask(self, teams):
        self._answered.clear()
        self._call("ask", m.describe_teams(teams))
        self._answered.wait()
        return self._answer

    def answer(self, ok):
        self._answer = ok is True
        self._answered.set()

    def open_backups(self):
        path = os.path.abspath(m.BACKUP_DIR)
        os.makedirs(path, exist_ok=True)
        os.startfile(path)


def main():
    import webview   # only the window needs it, not the tests
    os.makedirs(DATA_DIR, exist_ok=True)
    os.chdir(DATA_DIR)   # backups and downloads go here, wherever the program is
    if getattr(sys, "frozen", False):
        register_link()
    api = Api(sys.argv[1] if len(sys.argv) > 1 else "")
    api._window = webview.create_window("FC Squad Updater", PAGE, js_api=api, width=1000, height=700,
                                        min_size=(820, 600))
    api._window.events.closing += api._may_close
    sys.stdout = api
    webview.start(gui="edgechromium")


if __name__ == "__main__":
    main()
