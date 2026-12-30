# ps4cecie.elf

Decrypts and encrypts PS4 saves on request (TCP port 1234). Sent to GoldHEN's BinLoader by `ps4.py`.

Build of [hzhreal/cecie-payload](https://github.com/hzhreal/cecie-payload), commit
`68be1b87f5d55046223ba52ec3abd04ac3561acc` with `changes.patch` applied
(saves opened in the PS4's own folders, notifications, a command to stop it, and no killing of the
previous instance). Licensed under the
[GPL-3.0](https://github.com/hzhreal/cecie-payload/blob/68be1b87f5d55046223ba52ec3abd04ac3561acc/LICENSE).

To rebuild it on Debian, with `clang-18`, `lld-18` and the
[PS4 payload SDK v0.9](https://github.com/ps4-payload-dev/sdk/releases/tag/v0.9):

```sh
git apply /path/to/changes.patch
export PS4_PAYLOAD_SDK=/path/to/ps4-payload-sdk LLVM_CONFIG=/usr/bin/llvm-config-18
make
```
