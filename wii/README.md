# Melee Unlocked

Super Smash Bros. Melee running natively on the Wii as a Homebrew Channel program, from your own
disc image, with a launcher and Slippi Online.

- **The game** is the original game code: the decompilation's matching build, placed at the
  GameCube's addresses, so it behaves exactly as on a GameCube and GameCube Gecko codes work. The
  parts of the GameCube's SDK a Wii can't run (OS, VI, PAD, DVD, EXI, the memory card, ARAM, AX/DSP
  sound, THP) are replaced by the port's own, over libogc. **Melee** in the launcher is the game as
  your disc has it: none of Slippi's or 20XX's code unless a setting of yours says so, but for
  widescreen on a Wii set to 16:9.
- **The launcher** comes up first: Melee, Slippi Online or a mod, with settings and help.
- **Slippi Online** is a Slippi client on the Wii itself, with rollback, against players on Slippi
  Dolphin, over a LAN adapter or Wi-Fi.

Setting up for the first time: [the quick start](QUICKSTART.md).

Unofficial: not made by, affiliated with or endorsed by Nintendo or Project Slippi. No game files
are in this repository or in a release.

**Contents:** [What works](#what-works) · [What you need](#what-you-need) ·
[Installing](#installing) · [The launcher](#the-launcher) · [Slippi Online](#slippi-online) ·
[20XX](#20xx) · [Controllers](#controllers) · [Cheats](#cheats) ·
[Files on the SD card or USB drive](#files-on-the-sd-card-or-usb-drive) ·
[When something goes wrong](#when-something-goes-wrong) · [Building](#building) ·
[The source](#the-source) · [Credits and licences](#credits-and-licences)

## What works

| | |
|---|---|
| The game | All modes, sound and music, movies, saves (on the SD card or USB drive), 480p with a component cable |
| Slippi Online | Slippi 3.7.0's Direct and Unranked, with rollback, over a wired connection or Wi-Fi; quick chat, connect code history, rumble |
| Replays | Every online game as a `.slp` file; Melee's own games too, with **Record Melee's games** |
| Console mirroring | Slippi Launcher can connect to the Wii to watch, record or relay games |
| Slippi's offline codes | For Melee, each off until you turn it on: UCF 0.84, lag reduction, PAL balance, Stealth/Tournament/Friendlies, frozen stages, ledge grab and wobbling limits, safety. Widescreen follows Wii Settings |
| 20XX | 20XX Hack Pack (or another 1.02 mod) from its own disc image; part of its menu in Slippi Online |
| Cheats | Your own Gecko codes, offline |
| Controllers | GameCube controllers; Classic Controllers on Wiis without GameCube ports |

Not there: Ranked (left out), Teams and Party (not supported yet: hidden on the Online Play
screen), a delay-based netcode (rollback only), and any disc other than NTSC 1.02.

## What you need

- A Wii with the [Homebrew Channel](https://wiibrew.org/wiki/Homebrew_Channel) and an SD card
  (FAT32), or a FAT32 USB drive in its place. Settings, saves, logs and Slippi's files are in
  `/apps/melee-unlocked` on whichever of the two the Homebrew Channel starts Melee from.
- Your own NTSC 1.02 disc image (`GALE01`, revision 2): a plain, uncompressed image with a name
  ending in `.iso` (rename a `.gcm`; CISO and NKit images are not read). The launcher's **Game
  info** checks it: a 1:1 copy has the MD5 `0e63d4223b01d9aba596259dc155a174`.
- A GameCube controller, or a Wii Remote with a Classic Controller.
- For Slippi Online: an internet connection set up in Wii Settings, and a Slippi account (log in
  once with [Slippi Launcher](https://slippi.gg) on a PC).

## Installing

1. Extract the release zip onto the top of the SD card (or the USB drive you start it from). It
   adds `apps/melee-unlocked` and two files beside it. (To make the zip: [Building](#building).)
2. Put your disc image on the SD card or a USB drive as `/apps/melee-unlocked/game.iso`.
3. For Slippi Online, copy your account to `/apps/melee-unlocked/slippi/user.json` on that same drive:
   - on Windows, double-click `Copy my Slippi account (Melee Unlocked).bat` at the top of the drive;
   - or by hand, from Slippi Launcher's `netplay/User/Slippi/user.json` in
     `%APPDATA%\Slippi Launcher` (Windows), `~/Library/Application Support/Slippi Launcher`
     (macOS) or `~/.config/Slippi Launcher` (Linux).

   `user.json` is your login: keep it private.
4. Start **Melee Unlocked** from the Homebrew Channel.

To return to the Homebrew Channel: in the launcher, choose **Exit** (or press HOME on a Wii
Remote). During a game, hold **HOME** on a Wii Remote or its Classic Controller for a second, or
press the console's **RESET** button.

The disc image is looked for as `/apps/melee-unlocked/game.iso`, `/apps/melee-unlocked/GALE01.iso`,
`/games/GALE01.iso`, `/games/melee.iso` and `/melee.iso`, on the SD card and then on a USB drive.

## The launcher

| Item | |
|---|---|
| **Melee** | The game as the disc has it, or with the codes chosen in Settings |
| **Slippi Online** | Shown once there is a disc image, an account and Slippi's files. The first start makes Slippi's menus from your disc (about a minute) |
| **20XX** / **Modded Melee** | Shown with a mod's disc image; Left/Right picks among several |
| **Settings**, **Game info**, **Exit** | Game info shows the disc, its MD5 check, the account and Slippi's files |
| **Check for updates** | Looks for a newer release and installs it: see [Updates](#updates) |

| | GameCube controller | Wii Remote (sideways, or its pointer) | Classic Controller |
|---|---|---|---|
| Move | D-pad, stick | D-pad | D-pad |
| Choose / back | A or Start / B | 2 or A / 1 or B | a / b |
| Settings / Game info | X / Z | + / − | + / − |
| Help: what each item needs | Y | | y |
| Leave | the Exit item | HOME | HOME |

### Settings

Kept in `/apps/melee-unlocked/settings.ini`, on the drive Melee was started from.

| Setting | Choices (default first) | |
|---|---|---|
| Rumble | On, Off | Online |
| Delay frames | Auto, 1 to 4 | Online: see [the input delay](#the-input-delay) |
| Controller fix | Off, UCF 0.84, UCF 0.84 (stealth) | Offline |
| Lag reduction | Off, PD, PD + half VB | Offline: Slippi's lag reduction codes, as in Slippi Nintendont. PD reads the controllers once a frame at the same point; PD + half VB also starts each frame half a frame later, so it is shown sooner after its inputs. Slippi Online has its own (Polling Drift Fix + VB) |
| PAL balance | Off, On | Offline |
| Convenience | Off, Stealth, Tournament, Friendlies | Offline: Slippi's convenience codes |
| Frozen stages | Off, Pokémon Stadium, All | Offline |
| Gameplay | Off, Ledge grab limit, Wobbling limit, Both | Offline |
| Screen | Auto, 4:3, Widescreen 16:9, 16:9 with 4:3 inside | Slippi's widescreen code, in Melee and Slippi Online (20XX has its own). Auto follows Wii Settings |
| Safety | Off, On | Offline |
| Cheats | Off, On | Offline: see [Cheats](#cheats) |
| Replays | On, Off | Slippi Online's games |
| Console mirroring | On, Off | Slippi Online's games |
| Record Melee's games | Off, On | Replays and Console mirroring for Melee's games too: see below |
| Skip this screen | Off, On | Starts the last choice at once. Hold B as it starts to get the launcher back: on a GameCube controller, or with none plugged in, 1 or B on a Wii Remote (b on its Classic Controller) |
| Diagnostics | Off, On | Records each online game's timing: [docs/netplay.md](docs/netplay.md#diagnostics) |
| 20XX menu | Off, On | Slippi Online only. Shown with a 20XX image: see [20XX](#20xx) |

With every setting at its default, **Melee** runs no code but the disc's, with one exception: on a
Wii set to 16:9, Slippi's widescreen code, so the picture is widescreen (set **Screen** to 4:3 for
none). **Record Melee's games** brings Slippi's core codes into it, as Slippi Nintendont does: they
record the games (for Replays and Console mirroring, whichever is on), start at the VS character
select screen and unlock everything.

**Saves.** Melee asks before it makes its save, as on a GameCube. Slippi Online, Melee with
**Record Melee's games**, and 20XX or another mod never ask: their codes unlock everything, and
each makes its save by itself the first time, in a folder of its own, so Melee's save is never
written by them.

With a component cable and the Wii set to 480p, the game boots in 480p without asking; B held at
the start still asks.

### Updates

**Check for updates** on the main menu asks the separate MU release feed for a newer version,
on a screen of its own: "Checking for updates...", for up to 30 seconds. B goes back to the menu
at once; the check goes on, and choosing it again picks it up. It says when you are up to date, or
why it could not check. When there is a newer version, it is installed there and then:
the launcher downloads the release (over TLS), checks it against the SHA-256 GitHub gives, and
writes its files where the zip puts them, on the drive Melee was started from, as installing by
hand does; your settings, saves,
account and disc images are not in it, so they stay. Then start Melee Unlocked again. A new
version of Slippi Online comes this way: the matchmaking service only pairs players of Slippi's
current version.

## Slippi Online

Direct and Unranked against players on Slippi Dolphin 3.7.0, with Slippi's own rollback code and
the port's savestates. Teams and Party are not supported yet. How it works, and what was measured:
[docs/netplay.md](docs/netplay.md).

- **Wired plays best:** a USB LAN adapter with the ASIX AX88772 chip (Nintendo's Wii LAN Adapter,
  or a third-party one with that chip). The connection is the one chosen in Wii Settings.
- **On Wi-Fi** the port turns off the Wi-Fi driver's roaming scan, which stopped the link for some
  150 ms about every 10 seconds, and pauses WiiConnect24. If roaming can't be turned off, the game
  says so and returns to the Homebrew Channel. A Wii without a cable to the router can still play
  wired through a Wi-Fi extender or travel router with the adapter plugged into it.
- **The character select screen** shows the connection (LAN or WiFi); a game shows the ping in its
  corner.
- **Replays** go to `/apps/melee-unlocked/slippi/replays`, written as the game runs.
- **Console mirroring:** in Slippi Launcher, add the Wii under *Console Mirroring* (TCP 51441; the
  Wii announces itself on the local network).

### The input delay

A Wii replays fewer frames in a frame than a PC, so **Auto** picks the delay for each opponent
from the connection and the ping, as the match starts:

| Ping | Wired | Wi-Fi |
|---|---|---|
| 1 to 20 ms | 1 frame | 2 frames |
| Above 20 ms or unknown | 2 frames | 2 frames |

**Fast polling** requests 2 ms GameCube controller polls independently of network
prediction. It defaults to off and leaves offline PD + half VB timing alone.
**Early inputs** is a separate online option, also off by default. It enables
fast polling and exchanges provisional controller reports. A real input that
differs can still trigger rollback.

Selecting a number under **Delay frames** puts a delay setting on the online character
select screen instead, below the connection (LAN or WiFi): 1 to 9 frames with its - and +,
starting at 2 and kept from then on. More settings, by hand, in
`/apps/melee-unlocked/slippi/config.ini`: [docs/netplay.md](docs/netplay.md#configini).

## YouGame Online (beta)

**Online Play** in the launcher is one entry for both services, as in Melee Unlocked: YouGame's
matchmaking (Ranked, Unranked and Direct against Melee Unlocked players on PC and other Wiis) and Slippi's
(unchanged), Z on the Online Play screen switching between them. It opens on the service last used;
without a Slippi account (`user.json`) on YouGame. The
match itself is Slippi's netplay with rollback and the automatic input delay, over the Wii's own
UDP (LAN adapter or Wi-Fi): no PC in between.

- **Sign-in:** **YouGame account** in the launcher shows a code on the TV ("go to ... and enter
  ..."); approve it on a phone or PC. The launcher's status lines then name the account. Without
  it, the first search shows the same code on the character select screen. The sign-in is kept in
  `/apps/melee-unlocked/slippi/yougame.json` with the account's name: keep it private. No Slippi account is
  needed.
- **This copy to YouGame:** YouGame names no build for a Wii program, so the Wii asks as Melee
  Unlocked's self-started copies do and plays as the live Melee Unlocked release standing in for it
  (`"by": "listing"`, its version as `copy_version`), in that release's pool. Nothing needs
  listing, and each Melee Unlocked release is followed without a Wii update.
- **How it connects** (as Melee Unlocked does for a copy without YouGame's links helper): STUN,
  the YouGame ticket and queue, the match's room, then both sides punch through with probes to
  each other's LAN and internet addresses. When no probe gets through (two strict NATs), both
  sides agree to the room relay: the match's datagrams ride the room's connection, slower but
  playable. Room keys as Melee Unlocked's releases make them (Squad Strike builds: `-sq`):
  `mu-any-p2-sq` (Unranked, Direct), `mu-any-p2-rb58b00f4-sq` (Ranked).
- **Ranked:** YouGame's Ranked row plays Slippi's own Ranked screens (its GameSetup between games,
  whose steps now go to the opponent: `CMD_GP_COMPLETE_STEP` / `CMD_GP_FETCH_STEP`), a best-of-3
  set as Melee Unlocked plays it (`so_yg_ranked.c`, its Set translated): each game's start and
  result go to the room, the room settles a game when both report the same, and the set's result
  and rating come from YouGame ("Set won - 2:1, rating 1000 -> 1016" in the error box after it).
  Leaving a set before its end concedes it. Ranked Doubles is not on the Wii yet.
- **Melee Unlocked's chat and DEV tag:** the Wii sends Melee Unlocked's build message in a YouGame
  match (with Ranked's rules digest, which Melee Unlocked requires), so a Melee Unlocked player's
  typed lines reach it and show in Slippi's chat box. Quick chat from the Wii reaches them as
  Slippi's. The developers' accounts show "DEV" before their name. Voice is not on the Wii yet.
- **Z on Online Play: Slippi or YouGame**, as in Melee Unlocked. On Slippi's Online Play
  screen a line at the bottom says which service the next search uses ("YouGame Online
  Z: Slippi"); Z switches it, cancelling a search in progress. Not during a match, and not to
  Slippi without its account (`user.json`): the line says why for a moment. The choice is kept
  (`provider` in `settings.ini`), so the launcher opens on it next time. Both services use the
  same screens and netplay; the Online Play name shows "YouGame Online" for YouGame.
- **Both Unranked**: Unranked's slider (left / right on its row) is YouGame, Both or Slippi, as Melee Unlocked's.
  Both searches Slippi's and YouGame's queues at once and plays the first match found; it needs the Slippi
  account. The two searches take turns on the console's one UDP socket (`so_dual.c`).
- **Modes, compared with Melee Unlocked** (its online menu: YouGame Ranked, Unranked, Doubles,
  Friends, Squad Strike, Tournament; Slippi Direct, Unranked, Teams, Party): the Wii plays
  YouGame Ranked, Unranked and Direct, and Slippi's Unranked and Direct. YouGame's 4-player modes
  (Doubles, Friends lobbies, Squad Strike) are not on the Wii yet; Slippi's Ranked is Slippi's
  protected mode, and Teams and Party (3-4 players) are untested on the Wii.
- **Settings** (`/apps/melee-unlocked/slippi/config.ini`): `online_provider=yougame|slippi`,
  `yougame_site=`, `yougame_slug=` (default `melee-unlocked`), `yougame_build=` (the program
  whose SHA-256 names this build to YouGame; default `boot.dol` beside `slippi/`),
  `yougame_system=` (the system named for the stand-in build; default `linux-x64`). Tests only:
  `yougame_guest=1` (no sign-in) and `yougame_compat=` (a room key of the test's own).

## 20XX

Make your 20XX image with [20XX Hack Pack](https://github.com/DRGN-DRC/20XX-HACK-PACK)'s own
creator, from your NTSC 1.02 image, and put it in `/games`, `/apps/melee-unlocked` or the root of the SD card
or a USB drive (any name ending in `.iso` or `.gcm`). The launcher lists it as **20XX**: it starts
without Slippi and keeps its own saves. Any other 1.02 mod is listed as **Modded Melee**. Up to four
are listed.

20XX's own widescreen follows the launcher's Screen setting, and its lag reduction ("Are you
using HDMI?") works. Tested with 20XX 5.0.2.

### 20XX's menu in Slippi Online

To turn it on: with a 20XX image on the SD card or a USB drive, open the launcher's **Settings** (X;
+ on a Wii Remote) and set **20XX menu** to On. It is off by default, and listed only while a 20XX
image is found. It is Slippi Online's alone: Melee is never given it.

It gives the part of 20XX's debug menu that changes only sound or picture, with your image's songs
and files. **Extra** on the Online Play screen, under Direct, opens it (and Y, there or on the main
menu's first screen).

The stick or D-pad moves, A opens or plays, B goes back, Start leaves.

| | |
|---|---|
| Music | 20XX's playlists (a global one, the menu's, and one for each of nine stages) with any of the image's songs; music off; the stages' second songs off |
| Stage textures | 20XX's looks for Battlefield, Final Destination, Yoshi's Story, Fountain of Dreams, Dream Land and Pokémon Stadium, or a random one each match |
| Stage colors | Final Destination's custom colour |
| Shield colors | Each player's shield colour. Online, the first is yours |
| 20XX costumes | L and R on the character select screen give your character its costume's two others. Only your own character wears one |

Nothing else of 20XX's menu is there: the rest changes the game, and an opponent on plain Slippi
must be playing the same match. For the same reason none of 20XX's code runs, and a stage look or
costume is only used if its file is the original with another look: the first start with the
setting on checks the image's files (about 40 s). For 20XX 5.0.2, 49 of 75 stage looks and 242 of
254 costumes pass. The whole of it: [docs/20xx.md](docs/20xx.md).

## Controllers

- **GameCube controllers**, with rumble.
- **A Wii Remote with a Classic Controller** (or Classic Controller Pro) plays as the GameCube
  controller of its number when none is plugged in there: + is Start, ZR is Z, ZL a full L press,
  the right stick the C-stick. No rumble. A Wii Remote alone is for the launcher only.
- **HOME** on a Wii Remote (or its Classic Controller), held for a second during the game, leaves
  for the Homebrew Channel, as the console's RESET button does. In the launcher, HOME leaves at
  once.

## Cheats

Your own Gecko codes for NTSC 1.02, offline, with Settings' **Cheats** on:
`/apps/melee-unlocked/codes/GALE01.gct` on the drive Melee was started from (or else `/codes/GALE01.gct`
on the SD card or a USB drive), the file Nintendont and Dolphin use, under 512 KB.

- Read: RAM writes and fills (00, 02, 04, 06, 08), if codes (20–2E), their pointer forms, base
  address and end-if codes (42, 4A, E0, E2), and inserted code (C2).
- Left out: C0 codes, and codes that patch the SDK functions the port replaces. A code type that
  isn't read ends the list; the log says which.

## Files on the SD card or USB drive

All under `/apps/melee-unlocked/` on the drive the Homebrew Channel starts Melee from (the SD card, or a
USB drive). The disc and mod images can be on either.

| Path | What |
|---|---|
| `boot.dol`, `meta.xml`, `icon.png` | The program |
| `game.iso` | Your disc image |
| `settings.ini` | The launcher's settings |
| `card/` | Melee's saves, one `.gci` each (memory card slot A). Slippi's are in `cardslippi/`, a mod's in `card20xx/` or `cardmod/` |
| `codes/GALE01.gct` | Your cheats |
| `slippi/user.json` | Your Slippi account. Keep it private |
| `slippi/netplay.gct`, `slippi/files/`, `slippi/patches/` | Slippi's online code, menu files and patches, from the release zip. The launcher makes the patched menus from your disc |
| `slippi/replays/` | Replays |
| `slippi/config.ini`, `slippi/rumble.txt`, `slippi/delay.txt` | The online client's settings |
| `20xx.ini`, `20xx-stages.txt` | The 20XX menu's values, and the file check's verdicts (delete it to check again) |
| `logs/log.txt` | The log; the four runs before it as `log-1.txt` to `log-4.txt` |
| `logs/diag/` | With Diagnostics on, a record of each online game |

## When something goes wrong

- **An item or setting is missing in the launcher:** Help (Y) lists what each one needs and
  whether it is there.
- **A crash** is shown on the screen and written to `logs/log.txt`: where, the registers, the
  calls. A game that stops (no new frame for 5 s) is logged with what it waits in.
- **Skip this screen is on and the launcher won't come back:** hold B from before the program
  starts, or set `skip=0` in `settings.ini`.
- **Online games run badly:** turn Diagnostics on, play, and read the records with
  `wii/tools/gamelog.py` ([docs/netplay.md](docs/netplay.md#diagnostics)).

## Building

You need:

- devkitPro's `wii-dev` packages with **libogc 3.1.0** exactly (devkitPro's 2026-05-03 release,
  the one the port is built and tested with): devkitPPC (GCC 12 or newer), libogc, libfat, and
  `ppc-zlib`;
- CMake 3.25 or newer, Ninja, Python 3.9 or newer;
- the decompilation's own matching build, which needs your `main.dol`: see
  [the main README](../.github/README.md). `ninja` makes `build/GALE01/main.dol` and `main.elf`.

```sh
python configure.py && ninja      # the matching build
cmake --preset wii
cmake --build --preset wii        # build/wii/melee.dol (and melee.elf, melee.map)
```

The preset expects that devkitPro in `/opt/devkitpro-libogc-3.1.0`, and configuring stops when
libogc is another version. Elsewhere:
`cmake -S . -B build/wii -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Wii.cmake`.

| Option | Default | |
|---|---|---|
| `MELEE_ORIG_CODE` | `ON` | The game as the matching build links it. `OFF` builds the game's C sources with GCC instead: no launcher, Slippi Online or Gecko codes, and its floating point differs from the GameCube's |
| `MELEE_DECOMP_ROOT` | this checkout | Takes the matching build from another checkout |

The release zip holds the files for the Wii's SD card or USB drive, with Slippi's files downloaded
from Project Slippi's GitHub (pinned and checked by SHA-256 in `wii/tools/slippi_files.py`). Your
disc image only gives the patched files' checksums; nothing of it goes in.

```sh
python3 wii/tools/make_release.py --iso Melee.iso      # build/release/melee-wii-v1.1.1.zip
```

The version is `MELEE_WII_VERSION` in `wii/src/launcher.h`.

## The source

| | |
|---|---|
| `cmake/Wii.cmake` | The build: the SDK and port libraries, Slippi, the DOL |
| `wii/src` | The SDK over libogc, the start (`main.c`, `boot_mem2.S`), Gecko codes, 20XX (`mod_*.c`) |
| `wii/src/launcher`, `wii/src/launcher*.c` | The launcher |
| `wii/src/slippi` | The Slippi client, with ENet (`enet/`) |
| `wii/slippi/gecko` | Slippi's Gecko codesets, built |
| `wii/include` | Headers for building the game's and the SDK's sources with GCC |
| `wii/tools` | The build's tools, the release's, and the PC side of the tests |
| `wii/release` | The release zip's own files |
| `libs/wiilib` | Files, the log, the system buttons, the GameCube disc reader |

- [docs/internals.md](docs/internals.md): how the port works, the memory layout, what a Wii does
  that Dolphin doesn't, testing.
- [docs/netplay.md](docs/netplay.md): the client, rollback, the input delay, Wi-Fi, Diagnostics.
- [docs/20xx.md](docs/20xx.md): 20XX and its menu.

## Credits and licences

- The game's decompilation: [doldecomp/melee](https://github.com/doldecomp/melee) and its
  contributors.
- [Project Slippi](https://github.com/project-slippi): Slippi, its online code and files. The
  client in `wii/src/slippi` is GPL (`wii/src/slippi/LICENSE`).
- [SlippWii](https://github.com/2gifts/SlippWii) by 2gifts: Slippi Online on a real Wii.
  [Slippi Nintendont](https://github.com/project-slippi/Nintendont): the console connection's
  protocol.
- [ENet](http://enet.bespin.org/) by Lee Salzman (MIT, `wii/src/slippi/enet`).
- [20XX Hack Pack](https://github.com/DRGN-DRC/20XX-HACK-PACK). Nothing of it is in this
  repository.
- [DejaVu fonts](https://dejavu-fonts.github.io/) (`wii/src/launcher/DejaVu-LICENSE.txt`); MD5 by
  L. Peter Deutsch (`wii/src/launcher/md5.c`).
- `libs/wiilib`: MIT (`libs/wiilib/LICENSE`).
