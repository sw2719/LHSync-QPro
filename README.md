# LHSync QPro

This project is a fork of [QuestLHSync](https://github.com/CreoleVR/QuestLHSync) by CreoleVR.

LHSync QPro is developed and tested on the **Meta Quest Pro**.
While it still does work on Quest 3/3S, Steam Frame and Galaxy XR, they're supported on a best-effort basis.
Nothing is tuned or tested on them, and fixes specific to them only come from upstream
[QuestLHSync](https://github.com/CreoleVR/QuestLHSync).

# Overview

Lighthouse trackers and controllers aligned to a Quest's or a
Steam Frame's own tracking, with no tracker mounted to HMD required. The headset's
tracking cameras see the laser flashes of SteamVR base stations, and
LHSync QPro uses them to keep the lighthouse space aligned with the
headset's tracking space.

It has two parts: a **headset part**, which serves what the cameras see on your
local network (a Magisk module on a Quest, a user service and a small SteamVR
driver on a Steam Frame), and a **SteamVR driver** for the PC, which solves the
alignment and applies it to every lighthouse device.

![The LHSync QPro dashboard page](docs/dashboard.png)

Steam Frame support is by [@NotZoeyDev](https://github.com/NotZoeyDev).

Galaxy XR support is by [@stearnsbq](https://github.com/stearnsbq), with the
[questlhsync-galaxy-xr](https://github.com/stearnsbq/questlhsync-galaxy-xr)
headset module.

## Requirements

- **A supported headset**
  - Quest Pro
  - Quest 3/3S (best-effort)
  - Steam Frame (best-effort)
  - Galaxy XR (best-effort)
- **SteamVR Base stations 1.0 or 2.0**,
- **Windows with SteamVR**, with headset running PCVR streaming app.
- The PC and the headset on the **same local network**.
- At least **one lighthouse device switched on** (e.g., a tracker or an Index
  controller). SteamVR only sees base stations while one is on.

## Install

Each device has its own file in
[Releases](https://github.com/sw2719/LHSync-QPro/releases).

1. **Headset:**
   - **Quest:** install `LHSync-quest-module-<version>.zip` in the Magisk
     app (**Modules > Install from storage**) and reboot. Or over adb:

     ```
     adb push LHSync-quest-module-<version>.zip /sdcard/Download/
     adb shell su -c "magisk --install-module /sdcard/Download/LHSync-quest-module-<version>.zip"
     adb reboot
     ```

   - **Steam Frame:** in Desktop Mode, open `LHSync-frame-installer.flatpak`
     in Discover, then start **LHSync QPro Installer** and click **Install**. Or
     copy `LHSync-frame-module-<version>.tar.gz` to the Frame and, in a
     terminal on it or over ssh:

     ```
     tar xzf LHSync-frame-module-<version>.tar.gz
     LHSync-frame/install.sh
     ```

     Either way, SteamVR on the headset restarts once to load its driver.

2. **PC:** run `LHSync-steamvr-installer.exe`. It downloads the latest
   release, installs the driver to `%LOCALAPPDATA%\QuestLHSync\questlhsync`,
   registers it with SteamVR (in place of a copy you registered by hand) and
   offers an update whenever a newer release is out. It closes SteamVR if it's
   running.

   Or by hand: extract the `questlhsync` folder from
   `LHSync-steamvr-<version>.zip` somewhere permanent and, with SteamVR
   closed, register it:

   ```
   "C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\vrpathreg.exe" adddriver "C:\path\to\questlhsync"
   ```

3. Turn off SpaceCalibrator, OpenVR-SpaceSync or anything else that moves
   lighthouse devices. Two tools correcting the same devices fight each other.

## First Use

1. Start SteamVR as usual after connecting headset with LHSync QPro.
    - LHSync should find the headset by itself. If it doesn't, try entering headset's IP address in the settings manually.
    - If you need to look at the status or adjust settings, open the dashboard and open LHSync QPro, or alternatively use the desktop window. 

2. Look around so the cameras catch the base stations.
    - On Quest Pro or 3/3S, the side cameras are used so point the side cameras towards base stations instead of directly looking at them.
    - On a Steam Frame, upper tracking cameras are used.
    - It should lock to an alignment within about half a minute.
    - Wear trackers or hold controllers in hands during this process. When base stations could be either way round, the
    devices you wear or hold solve the direction.

3. After play spaces are aligned, you can start playing.
    - If alignment feels a bit off, try pointing side cameras to base stations while you play.

- **Pause corrections** holds lighthouse devices where they are.
- **Record session** saves what the driver receives to a file, for bug reports.
- **Force recalibrate** drops everything learned about the alignment and starts
  over, for when it sits stuck on a wrong fit. It clears the sightings, the fit,
  the headset's saved alignment and pose timing, and an automatic reference frame
  (`stations.json`: pinned again from SteamVR's base stations, its level found
  again). Lighthouse devices go back to SteamVR's own places until the cameras
  have found the base stations again. A reference frame you measured yourself
  stays.

What a headset's cameras have seen is kept per headset, in
`%LOCALAPPDATA%\QuestLHSync\headsets\<model>-<id>\state.json` (the id is a hash
of its serial number), so switching between headsets doesn't seed one with the
other's alignment or pose timing. The `state.json` of earlier versions moves to
the first headset that connects. `stations.json`, the reference frame of your
base stations, is shared by all headsets.

## Settings file

Settings for LHSync QPro's SteamVR driver is located in `steamvr.vrsettings` under `"driver_questlhsync"`. 
`enable` and `headset` is only adjustable by manually editing config file.

| Key | Default value | Explanation |
|---|---|---|
| `enable` | `true` | Enable/disable LHSync driver |
| `host` | `""` | The headset's IP address(es), comma-separated. Use for networks that drop broadcasts |
| `headset` | `""` | A preferred headset's serial when multiple headsets answer |
| `anyHmd` | `false` | Run LHSync QPro even when connected headset isn't supported |
| `record` | `false` | Record every session (same as the button every time) |
| `gravity` | `true` | `false` turns off levelling by the lighthouse devices' accelerometers |
| `steadyStations` | `true` | `false` lets SteamVR move base stations by each new measurement instead of their average |

With a wired headset (SteamVR's headset is a lighthouse one, or tracked by a driver that isn't a streamer's: Index, Vive, Windows Mixed Reality, ...), LHSync switches itself off: no corrections, no levelling, no base station averaging, and the dashboard closes. `anyHmd` keeps it on for a headset it wouldn't otherwise accept (never a lighthouse one).

## Troubleshooting

- **"Looking for the headset":**
  The headset must be awake and on the same
  network. If your router drops broadcasts, set headset IP in settings.
  
- **"No camera frames":** the cameras only run while the headset tracks. Put it
  on. If it still doesn't work, check `%LOCALAPPDATA%\QuestLHSync\questlhsync.log`:
  a `no camera buffers found` line means the headset part doesn't know this
  headset or OS build yet. Please open an issue with that line. On the Frame, a
  "questlhsync_frame SteamVR driver isn't running" line means SteamVR on the
  headset hasn't restarted since the install. Run the following in terminal:
  ```systemctl --user restart steamvr.service```
  
- **"Waiting for base stations":** Turn at least one tracker or a controller tracked by lighthouse.
  Or check if base stations are on and not off or in standby/sleep.
  
- **"Finding the base stations" for a long time:** Point the cameras to each base station for a
  few seconds.

## Privacy and security

The PC side writes only to `%LOCALAPPDATA%\QuestLHSync` and only talks to the
headset. The headset part answers anyone on the local network without
authentication. It sends bright-spot positions (never images), the camera
calibration, and the headset's serial number, model and firmware. Use it on a
network you trust. It only reads the cameras while a PC is connected, and
patches nothing on disk. On the Frame, `lhsyncd` logs to the user journal
(`journalctl --user -u questlhsync`).

## Uninstall

- **Quest:** remove the module in the Magisk app and reboot.
- **Steam Frame:** click **Uninstall** in LHSync QPro Installer, or run
  `LHSync-frame/uninstall.sh` on the headset.
- **PC:** with SteamVR closed, click **Uninstall** in the installer, or run
  `vrpathreg removedriver "C:\path\to\questlhsync"` and delete
  `%LOCALAPPDATA%\QuestLHSync`.

## Building

Visual Studio 2022 with C++, the Android NDK, [Zig](https://ziglang.org) and
Python 3:

```
build.bat                        SteamVR driver + dashboard app (SteamVR closed) + out\LHSync-Installer.exe
build.bat installer              only the installer
python magisk\build_module.py    Quest module (Magisk), into out\
python frame\build.py            Steam Frame package, into out\
python release.py                the release files, into out\release-<version>\
python install.py                register driver\questlhsync with SteamVR
python install.py headset        install the module over adb, no reboot
```

Zig cross-compiles the Steam Frame package (`zig` on PATH, or `ZIG` set to it).
On the Frame itself or any arm64 Linux, `frame/build.py` uses `cc` and `c++`
instead.

The Steam Frame's installer app is a Flatpak, built on Linux for the machine's
own architecture (so on the Frame, or any arm64 Linux) with
`python3 frame/installer/build.py`, into
`out/LHSync-frame-installer-<version>.flatpak`. It needs flatpak-builder
and the GNOME SDK:
`flatpak install --user flathub org.flatpak.Builder org.gnome.Sdk//50`.
`release.py` adds it to the release files as `LHSync-frame-installer.flatpak`
when it's in `out/`.

`lhsyncd`'s core (`src/headset/lhsyncd.c`) is shared by both headsets; each adds
its own side behind `src/headset/headset.h` (`magisk/src/quest.c`,
`frame/src/frame.c`).

## License

MIT, see [LICENSE](LICENSE). Third-party code is listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

LHSync QPro is not affiliated with Meta or Valve. Meta Quest is a trademark of
Meta Platforms, Inc.; Steam Frame and SteamVR are trademarks of Valve
Corporation. Rooting a headset and running code inside its system services is
at your own risk.
