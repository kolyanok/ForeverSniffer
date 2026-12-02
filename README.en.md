# ForeverSniffer for macOS ARM64

English | [Русский](README.md)

An experimental game packet sniffer for **WoW Forever 1.60.1.71139** on Apple Silicon. It writes decrypted CMSG and SMSG messages in PKT 3.1 format. A local controller starts and stops recording without requiring you to exit the game.

This repository contains the sniffer source code, controller, PKT inspection tool, and tools for preparing a diagnostic application. World of Warcraft files, accounts, game settings, and real captures are not distributed.

## Compatibility

- macOS 14 or later, Apple Silicon, and native ARM64 Python 3.
- Xcode Command Line Tools for building (`clang`, `lipo`, `codesign`).
- The exact client version **1.60.1.71139**. Original executable SHA256: `34547f0b75dbcf99af2e0ec1cc71ab80092e1b487ea0217b94795ab6a015a3a0`.
- Game updates require newly researched addresses and signatures. This profile does not support Retail, Intel Macs, or other builds, including the older Forever 71037 build.

## Build and install

Close WoW. From the repository directory, run:

```sh
/usr/bin/arch -arm64 /usr/bin/python3 sniffer.py --build
./Install.command
```

The default application path is `/Applications/World of Warcraft/_forever_/World of Warcraft.app`. The installer verifies the version and SHA256, creates a complete verified application backup in `backups/`, prepares a separate diagnostic copy, and replaces `Contents` with rollback on failure. It does not read account data or change game data, `WTF`, the server, certificates, or Battle.net settings.

For a custom installation path, run these commands explicitly:

```sh
python3 prepare_client.py --prepare --source-app "/path/to/World of Warcraft.app"
python3 prepare_client.py --install --source-app "/path/to/World of Warcraft.app" --confirmed-closed
```

`--confirmed-closed` means you have personally verified that the game is fully closed. Do not install while Battle.net is updating or repairing game files. If a repair leaves behind an unrecognized library with the same name, the installer refuses to replace it; use a clean application copy.

To verify the installed application:

```sh
./Start.command --check
python3 prepare_client.py --check
```

Preparing the diagnostic copy adds a load command for `ForeverSniffer.dylib`, retains the ARM64 executable, and signs the application locally so it can load the library. Neither a prepared game executable nor a prepared application bundle is included in this repository.

## Record packets

1. Launch Forever using the **Play** button in Battle.net and enter the world.
2. Open `Start.command`, or run `./Start.command` in Terminal.
3. Wait for `Recording` and an increasing `Packets` counter.
4. Press **Ctrl+C** in the sniffer window to stop recording. The game keeps running.

Captures are saved in `captures/`, with a new file for each session and permissions set to 0600. The sniffer does not send anything over the network. Captures can contain private in-game messages; do not add your dumps to a public repository.

```sh
./Start.command --status
./Start.command --stop
./Start.command --pid 12345 --locale ruRU
./Start.command --output-dir "/path/to/captures"
python3 inspect_pkt.py captures/NAME.pkt
python3 inspect_pkt.py captures/NAME.pkt --json
```

If multiple diagnostic clients are running, select one with `--pid`. For a custom installation path, pass `--client-app "/path/to/World of Warcraft.app"`. By default, the locale is read from `WTF/Config.wtf` next to the application; `--locale` changes the PKT locale tag, not the game language.

Battle.net may restore the original executable. If that happens, reinstall the diagnostic copy for the same verified build. `--check` distinguishes between the original and diagnostic executables.

## Restore the original application

Close WoW and open `Restore.command`. The tool uses the verified backup from the latest installation. If Battle.net has already modified or updated the application, restoration refuses to overwrite it.

For a custom installation path:

```sh
python3 prepare_client.py --restore --source-app "/path/to/World of Warcraft.app" --confirmed-closed
```

## How capture works

The library loads with the diagnostic application, waits for the code to be unpacked, and verifies the first 16 bytes of both functions before installing hooks. The outgoing hook is `NetClient_Send2` at RVA `0x10a75bc`; the incoming hook is `NetClient_HandleData` at RVA `0x10a7d50`. Outgoing messages are read from CDataStore when NetClient is in state 5. These are send attempts; delivery results are not tracked.

Incoming recording begins after the server greeting. Containers `0x4e000d` and `0x4e000e` are skipped; unpacked inner messages are recorded during the client's recursive calls. Connection indices 0 and 1 are stored explicitly, while automatic routing is marked as `4294967295`.

The ARM64 gateway preserves integer and SIMD registers, NZCV, FPCR, and FPSR. The controller uses a Unix socket in the private `/tmp/forever-sniffer-UID` directory; recording commands are accessible only to the current user. Stopping waits for active callbacks to finish.

`profile.json` documents the researched build, offsets, and SHA256 values. Application preparation records the hashes of the locally prepared executable and library. After rebuilding the library, prepare and install the application again.

## Checks and limitations

Run `./tests/run.sh` to repeat the recording and PKT structure checks.

The source builds with `-Wall -Wextra -Werror`. Preparation, installation, and restoration have been checked on a separate working copy of the application. Hashes, the complete code signature, and synthetic PKT recording have been verified. This does not confirm a complete Battle.net login or capture of every in-game scenario on another machine.

The PKT contains the actual build number, **71139**. WowPacketParser must support this build to decode its fields in detail. `inspect_pkt.py` checks the file structure and displays numeric opcodes; it does not decode game fields or substitute a different version.

## Licenses and sources

The sniffer code is licensed under GPL-2.0-or-later; see [LICENSE](LICENSE). The ARM64 hook and gateway are also available under MIT; see [MIT-LICENSE](MIT-LICENSE).

The approach and format draw on these open-source projects:

- [Whiff](https://github.com/Zedron/Whiff)
- [Katy](https://github.com/Konctantin/Katy)
- [TrinityCore PacketLog](https://github.com/TrinityCore/TrinityCore/blob/master/src/server/game/Server/Protocol/PacketLog.cpp)
- [WowPacketParser](https://github.com/TrinityCore/WowPacketParser)
