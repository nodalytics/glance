# Windows 11 VM in Docker (test glance against real Windows + real ACR)

A real **Windows 11** desktop VM, running under QEMU/KVM inside a Docker
container ([dockur/windows](https://github.com/dockur/windows)), for testing
glance on Windows without a physical box. This is the Windows half of **issue
#23** (validate the control backend on real hardware) and an end-to-end rig for
the north star: install the real **ACR Poker** client and have glance grab,
read and drive a live ACR window.

CI already builds + runs `ctest` on `windows-latest` (MSVC) every PR, so the
Windows **build + logic** is covered. What this VM adds is a real **desktop** —
to exercise the Win32 control backend (GDI BitBlt + `SendInput`) against a live
display, and to run glance against the actual ACR client.

> Windows 11, not a Server edition: ACR is a consumer desktop app, and desktop
> Windows is the realistic target.

## Prerequisites (host)

- `/dev/kvm` present, CPU virtualization (`vmx`/`svm`) with **nested virt** on
  (required on a cloud host). Check: `ls -l /dev/kvm`,
  `grep -oE 'vmx|svm' /proc/cpuinfo | sort -u`,
  `cat /sys/module/kvm_amd/parameters/nested` (or `kvm_intel`).
- Docker, with your user in the `docker` group (or `sudo`).
- ~40 GB free disk, a few GB RAM, a couple of cores.

The lab meets all of these (`/dev/kvm`, AMD-V + nested, 64 cores / 125 GB RAM).

## Security model

The VNC/RDP ports are bound to **loopback only** (`127.0.0.1`), never the
network — reach them through an SSH tunnel to the host:

```sh
ssh -L 8006:127.0.0.1:8006 -L 3389:127.0.0.1:3389 <host>
```

The VM password is **not committed**; put a strong one in a gitignored `.env`:

```sh
echo "WINVM_PASSWORD=$(openssl rand -hex 12)" > .env
```

The repo is shared into Windows **read-only** as `\\host.lan\Data`.

## Run

From this directory (after writing `.env`):

```sh
docker compose up -d           # first boot downloads + installs Windows 11 (~15-20 min)
# tunnel in (above), then watch/use the desktop at  http://127.0.0.1:8006  (noVNC)
#   or RDP to 127.0.0.1:3389   (user "glance", the password from .env)
docker compose down            # stop (the disk persists in ./storage/)
```

On the first boot, `oem/install.bat` runs automatically after Windows installs
and lays down the glance build toolchain (Chocolatey + VS 2022 Build Tools +
OpenCV + tesseract). The `oem/` folder is mounted at `C:\OEM`.

### Build + test glance on the VM

```powershell
powershell -ExecutionPolicy Bypass -File C:\OEM\build-glance.ps1
```

Copies the repo (read-only `\\host.lan\Data`) to `C:\glance-src`, then
configures, builds Release and runs `ctest` — the same steps as the CI windows
job, but on a real desktop.

### Install the ACR Poker client

`oem/install.bat` already pre-downloaded the official installer to the Desktop
(`SetupACR.exe`). Double-click it in the noVNC viewer — or run
`C:\OEM\install-acr.ps1` to re-download + launch — then finish the wizard and
account login (both are manual GUI steps; playing needs a real account). The
source is **official only** (`acrpoker.eu/download/` →
`play.acrpoker.eu/installer/SetupACR.exe`, never a mirror). glance can then grab
the ACR window (`POST /grab` with the window title, or a desktop grab) and
read/drive it.

## Files

- `compose.yml` — the VM (Windows 11, 6 cores / 8 GB / 64 GB disk, `/dev/kvm`,
  loopback ports, read-only repo mount).
- `oem/install.bat` — post-install toolchain.
- `oem/build-glance.ps1` — configure + build Release + `ctest`.
- `oem/install-acr.ps1` — download + launch the official ACR client.
- `storage/` — the VM disk; `.env` — the password. Both gitignored.

## Next step (the real #23 value)

A `glance-win32-itest` — the Win32 analog of `tools/x11_itest.cpp` (create a
window, drive `make_win32()` against it: grab, inject a click, confirm the
coordinate, type and confirm the keys) — run on this VM would close the Windows
side of #23 the way Xvfb + `glance-x11-itest` closed the Linux side.

> Run this VM only where you are entitled to a Windows license (dockur pulls
> Microsoft's official media), and use the ACR client in line with its terms.
