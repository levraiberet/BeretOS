# BeretOS

[Français](README.fr.md)

A small Linux system for any x86-64 PC, tuned first for mini PCs: little memory, few watts, no fan noise. One 70 MB file boots the whole system into RAM, with its own desktop, a Docker-compatible container host and a runner for Windows programs.

> Experimental personal project. Version 0.9 runs on one real mini PC and boots in virtual machines emulating Intel and AMD PCs. Other hardware is untested. Do not replace your daily system with it.

## One command

Everything is done with `beretos`. Type it in the Terminal app of the desktop, or over SSH from another computer (`ssh root@<address>`): it is the same command. `beretos help` lists the commands, `beretos help <command>` explains one, and Tab completes commands, options and names. Output is colored in a terminal and plain in a pipe; set `NO_COLOR=1` to turn colors off.

In the desktop terminal, the likely rest of a command appears in gray as you type, from your history, file names and `beretos` itself. Tab or the right arrow accepts it, Shift+Tab is the usual Bash completion, and `beretos config suggestions off` turns it off.

```sh
beretos status                                                  # health, network, storage, temperatures
beretos config                                                  # every setting
beretos config --profile minimal                                # or: server, ai, desktop
beretos config exe off                                          # one setting
beretos flame                                                   # what uses the memory, as a graph in the terminal
beretos wifi connect "My network" --password                    # asks for the password
beretos run --no-network tool.exe                               # a Windows program, without the network
beretos run --internet-only --read-only tool.exe                # the Internet but not your local network, files read-only
beretos access add alice --role container:web --for 7d --key alice.pub
beretos firewall allow 8080 --from 192.168.0.0/16
```

## What is different

**Windows programs run as ordinary processes.** The kernel recognises `.exe` files, so `./tool.exe` works from a shell, a script or `find -exec`. There is no Wine, no emulator, no background server and no Microsoft file: the program's machine code runs directly on the CPU, and the Windows functions it calls are implemented in C on top of Linux system calls (`passerelle/`, about 100,000 lines). It is also available [on its own, for any Linux distribution](https://github.com/levraiberet/passerelle). Each program is confined by namespaces and seccomp, and never runs as root.

**Containers without a daemon or systemd.** `gardien`, a 26 KB program that sleeps when idle, replaces both: it opens the Docker API on demand, runs health checks, restarts containers after a reboot, and keeps Podman's database in RAM with an atomic copy on disk.

**Built for AI agents.** `beretos-mcp` exposes the system through the [Model Context Protocol](https://modelcontextprotocol.io) over SSH, with no open port. It can be restricted to read-only:

```sh
claude mcp add beretos -- ssh root@<address> beretos-mcp
```

`beretos ai` hosts a local model behind an OpenAI-compatible API and frees its memory when unused:

```sh
beretos ai start Qwen/Qwen3-0.6B-GGUF:Q8_0
```

**Its own desktop.** `bureau/` is one C program: Wayland compositor, taskbar, start menu, file manager, settings, store and about fifteen applications, drawn without a GPU.

**You pay only for what you enable.** `beretos config` lists every setting. A disabled option leaves no process running and no module loaded.

**Access by role, with an end date.** `beretos access` gives each SSH key a role: everything, AI tools only, read-only, or a single container. The role and the expiry are written in `authorized_keys` and enforced by `sshd` itself, so nothing else runs.

**System services without full rights.** Wi-Fi and DHCP run under their own account with three capabilities; the clock and the log keep at most one. Landlock and seccomp take away the rest: none of them can read your data or stop another process. Everything is dropped once, before the service starts (`conteneurs/borne.c`).

**Windows programs get only what they use.** Before starting one, passerelle looks at what it asks for and cuts the network, sound, 3D or the right to start other programs when it has no use for them. Each permission can be changed in Settings or with `beretos permissions`. A program can be given the Internet without your local network, or your folder without the right to change it.

**BIOS settings from the running system.** `beretos bios` reads the menu description that the UEFI firmware leaves in memory and shows every setting with its name, value and choices, in about 4 ms. It can also change one, after saving the previous state. Reading works on the test machine; writing has only been tested on a copy of its firmware variables, never on real hardware.

**Full speed only when you act.** An application that draws frame by frame leaves gaps between frames, and the processor then settles at half speed. The desktop asks for full speed during the two seconds after a click, a key or the wheel, then returns to power saving. Measured on the test machine with Discord: 1.3 to 1.8 GHz before, 3.4 GHz after a key press, and 42 % less processor time for the same work when full speed is held. A window that is entirely covered is asked for 2 frames per second instead of 60.

**Memory you can account for.** `beretos flame` draws a flame graph of physical memory, including what `free` never shows: page descriptors, boot-time tables, DMA buffers, graphics memory. It guided version 0.9.4, which went from 721 MB to 614 MB of physical RAM on the 16 GB test machine (`free`: 148 MB to 111 MB, desktop and one container running). The system image now moves from RAM to the internal disk a few seconds after boot, and the compressed swap starts small and grows only when the kernel reports memory pressure.

**The same desktop inside a game.** `bureau/moteur/` builds the desktop as a C library: the host program gives it time, mouse and keyboard, and gets an image to put on a texture, such as a computer screen in a 3D scene. It starts no process and opens no window. At 1280x720 the test program uses 10 MB in total, and a frame where nothing changed costs almost nothing. Commands such as "reboot" go to the game, which decides what they do.

```c
beretos_open(1280, 720);
if (beretos_tick(dt)) upload(beretos_pixels());   /* each frame */
```

It currently builds on Linux only, without the terminal, the media player, sound or external programs. Windows, WebAssembly and game engine plugins are planned, not done.

**A status light.** On Intel NUC6 and NUC7 kits, the front ring stays off while all is well, and shows dim yellow, pulsing red or blinking red depending on how serious a problem is: stopped container, full or failing disk, lost network, overheating. Colours and brightness are set with `beretos light`. Elsewhere it uses a status LED exposed by Linux, if there is one (untested on real hardware).

## Measurements

Measured on a 2017 mini PC (Core i7-7567U, 16 GB, SATA SSD). They will differ on yours.

| | BeretOS 0.8.6 | BeretOS 0.9 | Ubuntu Server 26.04 |
|---|---|---|---|
| `podman run` of a small container, no network | 224 ms | 62 ms | 171 ms |
| Same, with a network | 409 ms | 204 ms | 259 ms |
| `podman exec` | 199 ms | 83 ms | |
| Windows event round trip, 32 other threads asleep | 62 µs, and could hang | 6 to 7 µs | |

From kernel start to all health checks passing: 1.9 s. `free` reports 111 MB in use with the desktop and one container running. Qwen3 0.6B (Q8) writes 23 tokens per second on the CPU and 17 on the integrated GPU.

With the `server` profile, `free` reports 56 MB in a virtual machine with two containers running.

Other results from 0.8.2 against that Ubuntu, one run each: 680,000 context switches per second against 396,000; compilation at the same speed; idle power worse, 1.0 to 1.4 W for the CPU against 0.34 W.

## Try it

Download `beretos.efi` from the [releases](https://github.com/levraiberet/BeretOS/releases), or build it. On x86-64 Linux with user namespaces, `gcc`, `make`, `flex`, `bison`, `bc`, `cpio`, `zstd`, `squashfs-tools`, `gpg`, `python3`, the `libelf` and `openssl` headers, and the `linux-firmware` files. No root needed. So far the build has only run on one Ubuntu machine: please report what is missing on yours.

```sh
KWORK=/dev/shm/kernel deploy/construire.sh 0.9.0   # about 10 min on 24 cores
deploy/essai-pc.sh ~/beretos/out-pc/beretos.efi    # boots it twice in QEMU, slow emulation
```

To boot a PC from it, with Secure Boot disabled:

1. Format a USB stick as FAT32 with the label `BERETOS_USB`.
2. Copy `beretos.efi` to `EFI/BOOT/BOOTX64.EFI`.
3. Put your public SSH key in a file named `authorized_keys` at the root of the stick.

Nothing is written to your disks. To keep data between reboots, `beretos disk format <disk> --erase` prepares a disk and **erases it**.

## Hardware

- **CPU:** any x86-64-v2 processor, so roughly 2009 and later. Microcode for common mini PC processors is included.
- **Ethernet:** Intel, Realtek, Broadcom, Aquantia, Atheros, Mellanox, USB adapters. **Wi-Fi:** Intel 8260 and 8265 only.
- **Display:** Intel graphics natively; AMD and NVIDIA through the firmware's framebuffer, at its resolution.
- Drivers other than those used by the test machines are enabled but have not been tried.

## Windows programs: what works

Tried successfully: 7-Zip, PuTTY, SQLite, ripgrep, jq, curl, and NSIS and Inno Setup installers, in 32 and 64 bits. Not supported: WPF, WinForms on .NET 5 and later, Direct3D 12, 32-bit 3D, drivers and anti-cheat software. Many other programs need functions that are still missing. Every test is recorded in [COMPATIBILITE.md](passerelle/COMPATIBILITE.md) (in French).

## Security

- SSH accepts keys only. The general image contains none.
- **The local screen opens a root terminal without a password**: physical access is full access.
- An AI connected with `beretos-mcp` has root rights unless you restrict it: `beretos config ai-access read-only`, or the `read-only` role of `beretos access` on its SSH key. The option is a guard rail, not a barrier, for whoever has an unrestricted key.
- Windows programs have no privileges. A program that uses the network can reach all of it, unless you choose `--internet-only`, `--local-only` or `--no-network`.
- The desktop itself still runs as root.
- After a power cut, a container created in the last three seconds may be forgotten. Volumes are not affected.

## Source tree

`kernel/` configuration · `rootfs/` base system (Alpine) · `bureau/` desktop · `passerelle/` Windows runner · `conteneurs/` gardien · `bios/` BIOS settings · `ia/` MCP server · `atelier/` on-demand software · `deploy/` build, network boot, signed updates · `appli/` remote desktop client for Windows · `tests/`

Commands are in English. The desktop, the code comments and some internal messages are in French.

## Licence

[GPL-3.0](LICENSE). Some icons come from the Papirus theme (GPL-3.0); the Selawik and Fluent fonts have their own licences in `bureau/polices/`. Trademarks belong to their owners. This project is not affiliated with Microsoft or Intel.
