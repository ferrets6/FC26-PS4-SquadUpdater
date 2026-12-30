# FC Squad Updater for PS4

Two programs in one package:

- **`app/`** is what you see: screens, controller and downloads. `ui.c` only draws in memory, so
  `preview.c` can test it and save the screens on a PC.
- **`engine/`** is a payload with the permissions to open saves. The app sends it to GoldHEN's BinLoader
  on the same PS4 and talks to it on local port 12027 (the messages are described in `main.c`). It ends
  when the app closes.

Saves are changed in place: the engine mounts the save, backs up its `DATA`, writes the squads, reads them
again, and puts the backup back if anything went wrong.

Two things learned the hard way:

- Downloads are not in the engine because it runs inside a system process that never restarts: after about
  ten runs the network library stopped working there until the next reboot.
- The PS4 refuses to install a package over an app that is already there (`0x80990088`) unless
  `sceAppInstUtilAppPrepareOverwritePkg` is called first. The app does it when it updates itself
  (`engine/update.c`); GoldHEN's Package Installer does not.

## Releases

A tag like `v1.07` builds the package with that version. Use two digits after the dot, always higher than
the last one: the app compares it with its own to offer the update.

## Build

The steps, with the exact version of every tool, are in
[`.github/workflows/app.yml`](../.github/workflows/app.yml). In short, on Debian or Ubuntu:

```sh
export PS4_PAYLOAD_SDK=/path/to/ps4-payload-sdk OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain
export LLVM_CONFIG=/usr/lib/llvm-18/bin/llvm-config
VERSION=1.07 ./build.sh /path/to/cecie-payload
```

It also runs the tests, and leaves `FCSquadUpdater.pkg` in `dist`.

## Licenses

The engine includes code of [cecie-payload](https://github.com/hzhreal/cecie-payload), so it is under the
GPL-3.0. `stb_truetype.h` is in the public domain and the Barlow fonts are under the
[OFL](app/fonts/OFL.txt). The rest is MIT, like the project.
