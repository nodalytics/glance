# Windows VM in Docker (build + test glance on Windows)

A real **Windows Server 2022** VM, running under QEMU/KVM inside a Docker
container ([dockur/windows](https://github.com/dockur/windows)), for building
and testing glance on Windows without a physical Windows box. This is the
Windows half of **issue #23** (validate the control backend on real hardware).

CI already builds + runs `ctest` on `windows-latest` (MSVC) on every PR, so the
Windows **build + logic** is covered. What this VM adds is a real Windows
**desktop**: the place to exercise the **Win32 control backend** (GDI BitBlt +
`SendInput`) against a live display — the same thing `glance-x11-itest` does for
X11 under Xvfb (PR #29). Server 2022 matches GitHub's `windows-latest`, so the
toolchain lines up with CI.

## Prerequisites (host)

- `/dev/kvm` present, CPU virtualization (`vmx`/`svm`) with **nested virt** on
  (required on a cloud host). Check: `ls -l /dev/kvm`,
  `grep -oE 'vmx|svm' /proc/cpuinfo | sort -u`,
  `cat /sys/module/kvm_amd/parameters/nested` (or `kvm_intel`).
- Docker, with your user in the `docker` group (or use `sudo`).
- ~40 GB free disk for the VM, a few GB RAM, a couple of cores.

The lab meets all of these (`/dev/kvm`, AMD-V + nested, 64 cores / 125 GB RAM).

## Run

From this directory:

```sh
docker compose up -d           # first boot downloads + installs Windows (~15-20 min)
# watch the install / use the desktop:  http://<host>:8006   (noVNC, no client needed)
# or RDP to <host>:3389   (user "glance", password "glance")
```

On the first boot, `oem/install.bat` runs automatically after Windows installs
and lays down the toolchain (Chocolatey + VS 2022 Build Tools + OpenCV +
tesseract). That is multi-GB and takes a while — watch it in the viewer.

When the toolchain is in, build + test glance (run it from an elevated
PowerShell in the VM — the `oem/` folder is mounted at `C:\OEM`):

```powershell
powershell -ExecutionPolicy Bypass -File C:\OEM\build-glance.ps1
```

It copies the repo (shared read-only as `\\host.lan\Data`) to `C:\glance-src`,
then configures, builds Release and runs `ctest` — the same steps as the CI
windows job. Stop with `docker compose down` (the disk persists in `./storage/`).

## Files

- `compose.yml` — the dockur/windows service (version, CPU/RAM/disk, KVM device,
  ports, and the repo + `oem/` mounts).
- `oem/install.bat` — runs once post-install; installs the build toolchain.
- `oem/build-glance.ps1` — configure + build + `ctest` glance on the VM.
- `storage/` — the VM's virtual disk (gitignored; created on first boot).

## Next step (the real #23 value)

The VM currently runs the same `ctest` as CI (fakes for input). To validate the
**Win32 control backend for real**, add a `glance-win32-itest` — the Win32 analog
of `tools/x11_itest.cpp`: create a known window, drive `make_win32()` against it
(grab the pixels, inject a click, confirm the `WM_LBUTTONDOWN` coordinate, type
and confirm the keystrokes), and run it on this VM's desktop. That closes the
Windows side of #23 the way Xvfb + `glance-x11-itest` closed the Linux side.

> Note: run this VM only where you are entitled to a Windows license; dockur
> pulls Microsoft's official media. Server 2022 has an evaluation period
> suitable for CI/testing.
