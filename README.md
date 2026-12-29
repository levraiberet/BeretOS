# BeretOS

[Français](README.fr.md)

A small Linux system for any x86-64 PC, tuned first for mini PCs: little memory, few watts, no fan noise. One 70 MB file boots the whole system into RAM, with its own desktop, a Docker-compatible container host and a runner for Windows programs.

> Experimental personal project. Version 0.9 boots in virtual machines emulating Intel and AMD PCs; on real hardware, only 0.8.6 has been used, on one mini PC. Do not replace your daily system with it.

## What is different

**Windows programs run as ordinary processes.** The kernel recognises `.exe` files, so `./tool.exe` works from a shell, a script or `find -exec`. There is no Wine, no emulator, no background server and no Microsoft file: the program's machine code runs directly on the CPU, and the Windows functions it calls are implemented in C on top of Linux system calls (`passerelle/`, about 60,000 lines). Each program is confined by namespaces and seccomp, and never runs as root.

**Containers without a daemon or systemd.** `gardien`, a 26 KB program that sleeps when idle, replaces both: it opens the Docker API on demand, runs health checks, restarts containers after a reboot, and keeps Podman's database in RAM with an atomic copy on disk.

**Built for AI agents.** `beretos-mcp` exposes the system through the [Model Context Protocol](https://modelcontextprotocol.io) over SSH, with no open port. It can be restricted to read-only:

```sh
claude mcp add beretos -- ssh root@<address> beretos-mcp
```

`beretos-ia` hosts a local model behind an OpenAI-compatible API and frees its memory when unused:

```sh
beretos-ia lancer Qwen/Qwen3-0.6B-GGUF:Q8_0
```

**Its own desktop.** `bureau/` is one C program: Wayland compositor, taskbar, start menu, file manager, settings, store and about fifteen applications, drawn without a GPU.

**You pay only for what you enable.** `beretos-options` lists every setting. A disabled option leaves no process running and no module loaded.

```sh
beretos-options                  # list
beretos-options profil minimal   # or: serveur, ia, bureau
beretos-options exe non          # one setting
```

## Measurements

Measured on a 2017 mini PC (Core i7-7567U, 16 GB, SATA SSD). They will differ on yours.

| | Before | With 0.9 changes |
|---|---|---|
| `podman run` of a small container, no network | 224 ms | 68 ms |
| Windows event round trip, 32 other threads asleep | 62 µs, and could hang | 6 to 7 µs |
| Local model Qwen3 0.6B Q8, writing | | 23 tokens/s (CPU), 17 (GPU) |

Ubuntu Server 26.04 on the same machine starts that container in 171 ms. The 0.9 figures come from its components installed on a running 0.8.6, not yet from a full 0.9 system.

With the `serveur` profile, `free` reports 56 MB in use in a virtual machine with two containers running, not counting the system image itself, which also stays in RAM.

Other results from 0.8.2 against that Ubuntu, one run each: 680,000 context switches per second against 396,000; compilation at the same speed; idle power worse, 1.0 to 1.4 W for the CPU against 0.34 W. Idle memory of the full system in 0.8.6, desktop included: about 360 MB.

## Try it

There is no ready-made image yet: you build it. On x86-64 Linux with user namespaces, `gcc`, `make`, `flex`, `bison`, `bc`, `cpio`, `zstd`, `squashfs-tools`, `gpg`, `python3`, the `libelf` and `openssl` headers, and the `linux-firmware` files. No root needed. So far the build has only run on one Ubuntu machine: please report what is missing on yours.

```sh
KWORK=/dev/shm/kernel deploy/construire.sh 0.9.0   # about 10 min on 24 cores
deploy/essai-pc.sh ~/beretos/out-pc/beretos.efi    # boots it twice in QEMU, slow emulation
```

To boot a PC from it, with Secure Boot disabled:

1. Format a USB stick as FAT32 with the label `BERETOS_USB`.
2. Copy `beretos.efi` to `EFI/BOOT/BOOTX64.EFI`.
3. Put your public SSH key in a file named `authorized_keys` at the root of the stick.

Nothing is written to your disks. To keep data between reboots, `beretos-disk init <disk> --yes` prepares a disk and **erases it**.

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
- An AI connected with `beretos-mcp` has root rights unless you restrict it: `beretos-options ia lecture`, or a forced command on its SSH key. The option is a guard rail, not a barrier, for whoever has an unrestricted key.
- Windows programs have no privileges, but their network access is not filtered.
- After a power cut, a container created in the last three seconds may be forgotten. Volumes are not affected.

## Source tree

`kernel/` configuration · `rootfs/` base system (Alpine) · `bureau/` desktop · `passerelle/` Windows runner · `conteneurs/` gardien · `ia/` MCP server · `atelier/` on-demand software · `deploy/` build, network boot, signed updates · `appli/` remote desktop client for Windows · `tests/`

Code comments and most messages are in French.

## Licence

[GPL-3.0](LICENSE). Some icons come from the Papirus theme (GPL-3.0); the Selawik and Fluent fonts have their own licences in `bureau/polices/`. Trademarks belong to their owners. This project is not affiliated with Microsoft or Intel.
