"""Update the squads directly on a jailbroken PS4, over the network.

  python ps4.py                  find the PS4 on the local network
  python ps4.py 192.168.1.50     use a specific PS4

Needs on the PS4: GoldHEN's FTP server, and Cecie running (it mounts the encrypted
save). Without Cecie the save is only backed up, nothing is changed.
"""
import io
import ipaddress
import json
import os
import re
import socket
import struct
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from ftplib import FTP, all_errors

import main as m

FTP_PORT   = 2121
CECIE_PORT = 1234
WORK_DIR   = "/data/fc-squad-updater"   # temporary folder on the PS4
CECIE_SAVE = "fc-squad-updater/save"     # the same folder, relative to Cecie's save directory (/data)


def local_hosts():
    """Addresses of the /24 networks this PC is on."""
    ips = {ipaddress.ip_address(ip) for ip in socket.gethostbyname_ex(socket.gethostname())[2]}
    # 100.64/10 (Tailscale & co.) is not private for ipaddress, so it is skipped
    nets = {ipaddress.ip_network(f"{ip}/24", strict=False) for ip in ips
            if ip.is_private and not ip.is_loopback and not ip.is_link_local}
    return [str(host) for net in nets for host in net.hosts()]


def is_ps4(ip):
    try:
        with socket.create_connection((ip, FTP_PORT), timeout=1) as s:
            s.settimeout(3)
            return b"GoldHEN" in s.recv(200)
    except OSError:
        return False


def find_consoles():
    hosts = local_hosts()
    with ThreadPoolExecutor(128) as pool:
        return [ip for ip, ok in zip(hosts, pool.map(is_ps4, hosts)) if ok]


class Console:
    def __init__(self, ip):
        self.ip  = ip
        self.ftp = FTP()
        self.ftp.connect(ip, FTP_PORT, timeout=30)
        self.ftp.login()

    def ls(self, path):
        """Entries of a folder as (name, is_dir), or [] if it does not exist."""
        lines = []
        try:
            self.ftp.cwd(path)
            self.ftp.retrlines("LIST", lines.append)
        except all_errors:
            return []
        entries = [(line.split(None, 8)[-1], line[0] == "d") for line in lines]
        return [e for e in entries if e[0] not in (".", "..")]

    def get(self, path):
        buf = io.BytesIO()
        self.ftp.retrbinary(f"RETR {path}", buf.write)
        return buf.getvalue()

    def put(self, path, data):
        self.ftp.storbinary(f"STOR {path}", io.BytesIO(data))

    def mkdir(self, path):
        self.ftp.mkd(path)

    def clean(self, path=WORK_DIR):
        """Delete our temporary folder."""
        for name, is_dir in self.ls(path):
            if is_dir:
                self.clean(f"{path}/{name}")
            else:
                self.ftp.delete(f"{path}/{name}")
        try:
            self.ftp.rmd(path)
        except all_errors:
            pass

    def cecie(self, request, **params):
        """Send a command to Cecie. Raises OSError if it fails or is not running."""
        body = {"RequestType": request}
        if params:
            body[{"rtDumpSave": "dump", "rtUpdateSave": "update"}[request]] = {**params, "selectOnly": []}
        with socket.create_connection((self.ip, CECIE_PORT), timeout=5) as s:
            s.settimeout(120)
            s.sendall(json.dumps(body).encode() + b"\r\n")
            reply = s.recv(1024)
        if b"srInvalid" in reply or not reply:
            raise OSError(f"Cecie could not complete {request}: {reply.decode(errors='replace')}")


def sfo_version(sfo):
    """APP_VER of a param.sfo, in the form "1.04"."""
    _, _, keys, values, count = struct.unpack_from("<5I", sfo)
    for i in range(count):
        key, _, length, _, value = struct.unpack_from("<HHIII", sfo, 20 + 16 * i)
        if sfo[keys + key:].startswith(b"APP_VER\0"):
            raw = sfo[values + value:values + value + length].rstrip(b"\0").decode()
            major, minor = raw.split(".")
            return f"{int(major)}.{minor}"
    return None


def find_saves(ps4, games):
    """Squads saves of the known games: dicts with game, folder, name, user, version."""
    saves = []
    for uid, _ in ps4.ls("/user/home"):
        for game in games.values():
            title  = game["titleId"]
            folder = f"/user/home/{uid}/savedata/{title}"
            names  = [n[6:] for n, _ in ps4.ls(folder) if re.fullmatch(r"sdimg_Squads\d+", n)]
            if not names:
                continue
            try:
                user = ps4.get(f"/user/home/{uid}/username.dat").split(b"\0")[0].decode()
            except (*all_errors, UnicodeDecodeError):
                user = uid
            try:
                version = sfo_version(ps4.get(f"/system_data/priv/appmeta/{title}/param.sfo"))
            except all_errors:
                version = None
            saves += [dict(game=game, folder=folder, name=n, user=user, uid=uid, version=version)
                      for n in sorted(names, reverse=True)]
    return saves


def dump(ps4, image, key, step):
    """Decrypt a save image on the PS4 and return its DATA file."""
    out = f"{WORK_DIR}/{step}"
    ps4.mkdir(out)
    ps4.put(f"{WORK_DIR}/save", image)
    ps4.put(f"{WORK_DIR}/save.bin", key)
    ps4.cecie("rtDumpSave", saveName=CECIE_SAVE, targetFolder=out)
    return ps4.get(f"{out}/DATA")


def rebuild(ps4, image, key, patched):
    """Return the save image with DATA replaced, after checking it decrypts correctly."""
    ps4.mkdir(f"{WORK_DIR}/in")
    ps4.put(f"{WORK_DIR}/in/DATA", patched)
    ps4.put(f"{WORK_DIR}/save", image)
    ps4.cecie("rtUpdateSave", saveName=CECIE_SAVE, sourceFolder=f"{WORK_DIR}/in")
    result = ps4.get(f"{WORK_DIR}/save")
    if len(result) != len(image) or dump(ps4, result, key, "check") != patched:
        raise OSError("the rebuilt save does not match, nothing was changed")
    return result


def install(ps4, path, new, original):
    """Overwrite the save on the PS4, putting the original back if the copy goes wrong."""
    try:
        ps4.put(path, new)
        if ps4.get(path) != new:
            raise OSError("the save was not copied correctly")
    except all_errors:
        ps4.put(path, original)
        raise


def confirm_teams(teams):
    """Ask before installing squads with teams the save does not have."""
    print(f"\nThese squads add {m.describe_teams(teams)}.")
    print("If the game is not up to date, they may have no name, crest or kits.")
    return input("Install them anyway? [y/N]: ").strip().lower() == "y"


def update(ps4, save, choose_squads, confirm=confirm_teams):
    """Back up a save, patch it with the squads returned by choose_squads(), install it."""
    title = save["game"]["titleId"]
    path  = f"{save['folder']}/sdimg_{save['name']}"
    image = ps4.get(path)
    key   = ps4.get(f"{save['folder']}/{save['name']}.bin")

    backup = os.path.join(m.BACKUP_DIR, "ps4", f"{save['uid']}_{title}_{save['name']}",
                          time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(backup)
    for name, data in ((f"sdimg_{save['name']}", image), (f"{save['name']}.bin", key)):
        with open(os.path.join(backup, name), "wb") as f:
            f.write(data)
    print(f"  Backup created: {backup}")

    try:
        ps4.cecie("rtKeySet")
    except OSError:
        print(f"\nCecie is not running on {ps4.ip}: start it on the PS4 and try again.")
        return False

    ps4.clean()
    ps4.mkdir(WORK_DIR)
    try:
        print("  Decrypting the save...")
        data_path = os.path.join(backup, "DATA")
        with open(data_path, "wb") as f:
            data = dump(ps4, image, key, "out")
            f.write(data)
        patched = m.patch_squads(choose_squads(), data_path)
        if patched is None:
            return False
        db       = data.find(m.T3DB, 1000)
        teams, _ = m.new_content(data[db:], patched[db:])
        if teams and not confirm(teams):
            return False
        print("  Encrypting and checking the new save...")
        new = rebuild(ps4, image, key, patched)
        if any(name.startswith(title) for name, _ in ps4.ls("/mnt/sandbox")):
            print(f"\n{save['game']['name']} is running: close it and try again.")
            return False
        install(ps4, path, new, image)
    finally:
        ps4.clean()
    return True


def main():
    if len(sys.argv) > 1:
        ip = sys.argv[1]
    else:
        print("Looking for PS4 consoles on the network...")
        found = find_consoles()
        if not found:
            sys.exit("No PS4 found. Enable GoldHEN's FTP server, or run: python ps4.py <ip>")
        ip = found[0] if len(found) == 1 else found[m.prompt_choice("Which PS4?", found)]
    print(f"PS4: {ip}")

    ps4   = Console(ip)
    saves = find_saves(ps4, m.load_games())
    if not saves:
        sys.exit("No Squads save found: save the squads once from the game first.")
    labels = [f"{s['game']['name']} {s['version'] or ''} - {s['user']} - {s['name']}" for s in saves]
    save   = saves[m.prompt_choice("Which save?", labels)]
    loc    = m.prompt_squads(save["game"])

    if update(ps4, save, lambda: m.download_squad_data(save["game"], loc)):
        print("\nDone! Load the squads from the game's menu.")
    else:
        sys.exit("Nothing was changed on the PS4.")


if __name__ == "__main__":
    try:
        main()
    except all_errors as e:
        sys.exit(f"ERROR: {e}")
