# CinéTOS 2.1

(c) 2026-2027 - [Atarinside.com](https://www.atarinside.com). Licensed under the GNU GPL v2 or later.

*Version française : [LISEZMOI.md](LISEZMOI.md)*

CinéTOS plays your films on an Atari ST, STE, Mega STE, TT or Falcon, with sound. The films stay on your computer or NAS, in
their usual format (MKV, MP4, AVI...). A small server converts them live, and the Atari receives them through a **CosmosEx**
or a **NetUSBee** network card. There is nothing to prepare: choose a film in the list, and it starts a few seconds later.

<p align="center">
<img src="screenshots/film-falcon.png" width="49%" alt="Film in 256 colours on a Falcon">
<img src="screenshots/bar-tt.png" width="49%" alt="Film and control bar on a TT">
</p>
<p align="center">
<img src="screenshots/list-ste.png" width="49%" alt="List of films on an STE">
<img src="screenshots/settings-ste.png" width="49%" alt="Picture settings on an STE">
</p>
<p align="center"><i>Falcon in 256 colours, TT and STE with 16 colours per band of 16 lines (emulator). Film: Big Buck Bunny,
(c) 2008 Blender Foundation, <a href="https://peach.blender.org">peach.blender.org</a>, CC BY 3.0.</i></p>

- **No conversion beforehand**, no extra file on your disks: everything is done while you watch.
- **Control bar with the mouse**: time slider, jumps, pause, frame by frame, volume.
- **Picture settings** during the film: brightness, contrast, saturation, tint.
- **Subtitles** inside the film: text or pictures, track chosen with one key.
- **The list shows a picture** and a short description of each film. Long titles scroll.
- **Six languages**: English, French, German, Spanish, Italian, Portuguese. Adding one only takes a text file.
- **STinG is not needed** with a network card.

## What you need

**On the Atari side**

- An ST, STE, Mega STE, TT030 or Falcon030 with a colour screen and 1 MB of memory at least. More memory gives a longer
  reserve of pictures.
- One of these two connections to your network:
  - a **CosmosEx** on the ACSI port. Its Raspberry Pi must have ffmpeg in `/usr/local/bin/ffmpeg`:
    [see here](https://github.com/Atarinside/CosmosEx-Media-Player#cosmosex-side), where a ready-made one is available;
  - a **NetUSBee** card (or compatible with EtherNEC) on the cartridge port. This is the only way on a Falcon.

**On the server side**

- Any computer or NAS which runs Docker, on the same network. Three processor cores are advised for 4K films.

### Picture modes

F1 in the list changes the mode. Only the ones your Atari can show are offered. Pictures per second, by machine:

| Atari | Connection | 16 colours | 16 colours per band | 256 colours |
|---|---|:---:|:---:|:---:|
| ST | CosmosEx | **12.5** or 25 | – | – |
| ST | NetUSBee | **12.5** | – | – |
| STE, Mega STE | CosmosEx | 12.5 or 25 | 12.5 or **25** | – |
| STE, Mega STE | NetUSBee | 12.5 | **12.5** | – |
| TT | CosmosEx | 12.5 or 25 | 12.5 or **25** | 12.5 |
| TT | NetUSBee | 12.5 or 25 | **12.5** | 12.5 |
| Falcon | NetUSBee | 12.5 or 25 | – | **12.5** |

- **In bold**: the mode used the first time.
- **16 colours per band**: the 16 colours change every 16 lines, so the whole picture shows many more of them.

### What was tested

On real machines: Mega STE and TT030 with a CosmosEx, Falcon030 with a NetUSBee. On an emulator only: ST and STE. Version 2.1
was tried on these three machines, in all their picture modes, without a cut.

## Installation

### 1. The server

The server is a Docker container. It can live on any machine which runs containers and can see your films: PC, NAS (Synology,
Unraid, QNAP, TrueNAS...), mini PC or server.

**1. Get the files**: green button *Code > Download ZIP* at the top of this page, or
`git clone https://github.com/Atarinside/CineTOS`.

**2. Write the folder of your films** in `docker-compose.yml`, in place of `/path/to/your/films`:

| System | Example |
|---|---|
| Linux PC | `/home/me/films` |
| Windows PC | `D:/Films` |
| Mac | `/Users/me/Movies` |
| Synology NAS | `/volume1/video` |

**3. Start the container**:

- **Linux PC or server, Windows, Mac**: install Docker (on Windows and Mac: Docker Desktop), then, in the CinéTOS folder:

  ```
  docker compose up -d --build
  ```

- **Synology NAS** (DSM 7.2 or later, model supported by Container Manager): copy the folder to the NAS, then
  *Container Manager > Project > Create*, and choose this folder and the `docker-compose.yml` inside it.
- **Unraid**: copy the folder to `/mnt/user/appdata/cinetos` and run `unraid/install.sh`. The settings are then on the Docker
  page. `docker-compose.yml` is not used there: the folder of the films is chosen on that page.
- **Another system**: the same `docker compose` command, or its own tool for Compose files.

**4. Check**: open `http://address-of-the-server:8321/`. The page says how many films and folders were found, not
counting what is inside the subfolders. If it shows 0 films and 0 folders, the path is wrong, or the container is not allowed to
read the folder: remove the `#` of the `user:` line in `docker-compose.yml` and put the
number of the account which can read it. On Windows, also allow port 8321 in the firewall.

Tested on Unraid and Linux. Not tested yet on Windows, Mac or Synology: your feedback is welcome.

The films folder is opened read-only: CinéTOS never changes your files. There is no password and nothing is encrypted:
**keep the server on your home network**, do not open its port on your internet router.

### 2. The Atari

1. Copy `CINETOS.TOS`, `CINETOS.INF` and the `LANG` folder (from `bin/`, or from the
   [Releases](https://github.com/Atarinside/CineTOS/releases) page) to the same folder of a writable drive.
2. In `CINETOS.INF`, write the address of your server on the first line, for example `192.168.1.10:8321`. Use numbers, not a
   name.
3. Run `CINETOS.TOS`. It looks for a CosmosEx, then for a network card.

## Keys

| In the list | |
|---|---|
| Arrows | choose a film, change the page |
| A letter or a digit | go to the first film which starts with it |
| Return | play |
| F2 | go on where you stopped |
| F1 | picture mode |
| F10 | language |
| Help | help |
| Esc | quit |

| During the film | |
|---|---|
| Mouse | control bar: buttons, and time slider to drag |
| Space | pause |
| Left, right | 1 minute; while paused, one frame |
| Up, down | 10 minutes |
| Return, Esc | jump now, or cancel. Several jumps in a row add up |
| + - | volume |
| F3 F4 | sound earlier, later |
| F5 F6 | brightness |
| R | picture settings. Arrows to adjust, Z to reset, Return when done |
| S | next subtitle track, then none |
| I | information |
| H, Help | help; the film then goes on |
| Esc | back to the list |

The settings are saved in `CINETOS.INF` when you leave. Two lines can be added by hand, for a network card:
`IP=192.168.1.50` gives a fixed address to the Atari instead of DHCP, and `B=300` sets the speed in KB/s instead of measuring
it. Try a lower value if the film stutters.

## Settings of the server

They are in `docker-compose.yml` (on Unraid: on the Docker page). After a change, run the same command or the project again.

| Variable | Default | |
|---|---|---|
| `AUDIO` | `original` | languages in order of preference, for example `fr` or `en,fr`; `original` is the default track of the film |
| `SUBTITLES` | `forced` | at the start: `forced` (only the passages in a foreign language), `full` or `none`, in the language of the TOS |
| `MAX_FILMS` | 3 | Ataris playing at the same time |
| `BUFFER_MB` | 24 | film converted in advance, per Atari |
| `THREADS` | 4 | decoding threads per film |

**Picture of a film in the list**: a picture stored with the film (same name, or `poster`, `folder`, `cover`...), then the
`/posters` folder, then the picture inside the file, or else a frame of the film.

## Adding a language

Copy `LANG\ENGLISH.LNG` under another name (8 capital letters at most), and translate what follows each `=`. It shows up with
F10. Nothing has to be recompiled, neither on the Atari nor on the server. A missing line is shown in English. If you send it
to us, we will add it here. The translations other than French and English have not been checked by native speakers yet:
corrections are welcome.

## If something goes wrong

- *The server does not answer*: check the address in `CINETOS.INF`, and open it from a browser.
- *The film does not open* (CosmosEx): ffmpeg is missing on the CosmosEx, see above.
- *STinG is using the network card*: start the Atari without STinG.
- CosmosEx Remote is paused during a film, and starts again afterwards.
- After an error, the details are in `CINETOS.LOG`, next to the program. Please attach it to your report.

## How it works

The Atari does very little: it reads, unpacks the tiles of 16x8 points which changed, and plays the sound (with the DMA, or with the YM2149 chip on the ST). The
server does the rest: for each picture it computes the best palettes for the machine which asked, and never sends more than
the Atari can show in time. See [DEVELOPER.md](DEVELOPER.md), [docs/FORMAT.md](docs/FORMAT.md) and
[docs/PROTOCOL.md](docs/PROTOCOL.md).

## Thanks

- **David Ascenso**, for [ST Video](https://github.com/DDRCREW-PROG/STVideo) (GPL v2 or later): the player of CinéTOS started
  from his, and several of his routines are still there.
- **[Jookie](https://www.atari-forum.com/memberlist.php?mode=viewprofile&u=677)**, for the CosmosEx, and **[Thomas Bernard (nanard)](https://www.atari-forum.com/memberlist.php?mode=viewprofile&u=24844)**, for its media streaming module, which carries the films.
- **Haltero / Abstract**, for [XNETFTP](https://github.com/Haltero-Abstract/XNETFTP) (MIT): the access to the NetUSBee card comes from it.
- **Paulo Simoes**, for the table of YM2149 levels (2012), distributed with Hatari (GPL v2 or later).
- **Red Hat**, for Liberation Sans (SIL OFL 1.1), used for the subtitles.
- The **Hatari** team, without whom nothing could have been tested.
