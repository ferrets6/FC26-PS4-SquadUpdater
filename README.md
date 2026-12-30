> [!WARNING]
> **Deprecated: this project moved to [FC-Squad-Updater](https://github.com/ferrets6/FC-Squad-Updater).**
> New versions of the PS4 app, the Windows app and the website are only there:
> [downloads](https://github.com/ferrets6/FC-Squad-Updater/releases/latest) · [website](https://fc-squad-updater.netlify.app/)

# EA FC PS4 Squad Updater

Update your EA FC 26 or FC 27 PS4 squads with the latest EA data — no need to relaunch the game.

**The easiest ways:** the [PS4 app](#ps4-app), which needs no computer, or the [Windows app](#windows-app-experimental).
Both need a jailbroken PS4 with GoldHEN.

**Without installing on the PS4 directly:**

|  | Web Version | Python CLI |
|--|-------------|------------|
| No installation | ✅ | ❌ |
| Works on any OS | ✅ | Windows only |
| Internet required | ✅ | ✅ |
| Your file stays local | ✅ (browser only) | ✅ |

---

## PS4 app

Choose the game and the squads with the controller, on the PS4 itself.

1. [Download `FCSquadUpdater.pkg`](https://github.com/ferrets6/FC26-PS4-SquadUpdater/releases/latest/download/FCSquadUpdater.pkg) and put it on a USB stick, or in `/data/pkg` over FTP.
2. Install it from GoldHEN's Package Installer.
3. Turn on the BinLoader server in GoldHEN's settings and open **FC Squad Updater**. Keep the game closed.

When there is a new version the app offers to update itself. To install one by hand, delete the old app
first: the Package Installer refuses it otherwise. The squads are in the saves of the games and the backups
in `/data/fcsquads/backup`, so nothing is lost.

→ **[ps4-app/README.md](ps4-app/README.md)**

---

## Web Version

**[fc26-ps4-squadupdater.netlify.app](https://fc26-ps4-squadupdater.netlify.app/)**

Drop your `DATA` file, pick the squads (latest or an older release), download the patched version.
All processing happens in your browser — your file is never uploaded anywhere.

→ **[docs/Web-Version.md](docs/Web-Version.md)**

---

## Python CLI

```bash
python main.py
```

Export your Squads save with [Apollo Save Tool](https://github.com/bucanero/apollo-ps4),
plug in your USB, run the script. Done.

Requires Python 3.8+ and Windows.

→ **[docs/Python-CLI.md](docs/Python-CLI.md)**

---

## Windows app (experimental)

Installs the squads straight on a jailbroken PS4 on your network, no USB needed.
[Download it](https://github.com/ferrets6/FC26-PS4-SquadUpdater/releases/latest/download/FCSquadUpdater.exe) and open it once:
after that, the website can open it for you. On the PS4 you only need
the FTP server and the BinLoader, both in GoldHEN's settings: the save is decrypted and encrypted by
[cecie-payload](https://github.com/hzhreal/cecie-payload), which the app sends by itself.

The app is not signed, so Windows may warn you the first time. It needs Microsoft's WebView2, already
included in Windows 11 and in most Windows 10 PCs. Backups are in `%LOCALAPPDATA%\FC Squad Updater\backup`.

---

## Directly on the PS4 from the command line (experimental)

```bash
python ps4.py
```

Finds your PS4 on the network, backs up the save, patches it and puts it back over FTP — no USB.
Works on any OS; same requirements on the PS4.

→ **[docs/Python-CLI.md](docs/Python-CLI.md#directly-on-the-ps4)**

---

## Documentation

| Page | Description |
|------|-------------|
| [Python CLI](docs/Python-CLI.md) | Installation, all flows, backup structure, configuration |
| [Web Version](docs/Web-Version.md) | How to use, how it works, self-hosting on Netlify |
| [Technical Reference](docs/Technical-Reference.md) | Algorithms, DATA format, RefPack, architecture |

Full details also available on the [**Wiki**](https://github.com/ferrets6/FC26-PS4-SquadUpdater/wiki).

---

## Credits & Sources

- **[xAranaktu/FIFASquadFileDownloader](https://github.com/xAranaktu/FIFASquadFileDownloader)** — The original Python implementation: EA server communication, RefPack decompression, squad file assembly. This project builds directly on top of that work. License: MIT — Copyright 2021 Paweł (xAranaktu)
- **[How to manually patch the PS4 squad header (YouTube)](https://www.youtube.com/watch?v=your-video-id)** — Video walkthrough explaining the binary header replacement process that this tool automates. Provided the foundation for understanding the PS4 save file structure and the T3DB/Type_Squads checksum mechanics.
- **[Apollo Save Tool](https://github.com/bucanero/apollo-ps4)** — The PS4 homebrew app used to export and import saves via USB. Required for both the Python CLI and web version workflows.

---

## License

MIT — see [LICENSE](LICENSE). `payload/ps4cecie.elf` and the engine of the PS4 app (`ps4-app/engine`) include
code of cecie-payload and are under the GPL-3.0; the fonts in `ps4-app/app/fonts` are under the OFL.
