# glance ↔ Kestrel integration

How to pair **glance** (the screen→control engine; eyes+hands) with
**Kestrel** (the poker decision brain) over a YAML **connector** file, and the
scripts that wire them together. glance reads the real table and clicks;
Kestrel decides. They never share code — they meet at HTTP.

```
          poll state (JSON)                         decide
  +---------+  <-----------------  +-----------+  ------------>  move
  | Kestrel |                      |  glance   |
  |  brain  |  ----------------->  | eyes+hands|  grab+parse / click+verify
  +---------+   act (move JSON)    +-----------+  <----  real ACR window
       ^                                 ^
       |  reads a connector .yaml        |  serves /grab /state /act_verify ...
       +---------------------------------+
         (JSON pointers map glance's reply fields to what the codec expects)
```

Division of labour: glance abstracts away everything that is not table play
(lobby, buy-ins, popups, device verification) and presents only the table over
HTTP; Kestrel polls `state`, and when it is the bot's turn it returns a move
that glance injects and verifies. glance re-grabs and re-parses the screen on
every poll, so table changes (re-seating, new hand) are handled on the glance
side.

---

## 1. Build & run glance

**glance's real deployment target is Windows** — ACR runs in a Windows guest
(dockur/windows), and glance runs in that same guest so its Win32 screen-grab
and input backends drive the real client. Linux is the dev build and the host
for the offline replay proof. Both build the same CLI and serve the same HTTP
surface; the Windows path leads.

### 1a. Windows (the ACR deployment)

Build (per `AGENTS.md`'s Windows setup):

- **Visual Studio 2022** with the C++ workload, plus **CMake**.
- The **prebuilt OpenCV Windows package** — `choco install opencv` or the
  official installer. OpenCV is linked, **never built from source** (no vcpkg
  source build).
- Configure with `-DOpenCV_DIR=<opencv>\build\x64\vc16\lib`, build
  `--config Release` (MSVC is a multi-config generator).
- Put `<opencv>\build\x64\vc16\bin` (the `opencv_world*.dll`) on `PATH` to run
  anything.
- Optional OCR: `choco install tesseract` and add `C:\Program Files\Tesseract-OCR`
  to `PATH` **before** configuring. The Win32 control backend needs nothing extra.

```powershell
cmake -B glance\build -S glance -DOpenCV_DIR=C:\tools\opencv\build\x64\vc16\lib
cmake --build glance\build --config Release --target glance
$env:PATH = "C:\tools\opencv\build\x64\vc16\bin;$env:PATH"   # opencv_world*.dll
# serve the ACR Spin&Go mapping on all interfaces so the Kestrel container can reach it
glance\build\Release\glance.exe serve `
    --mapping glance\packages\acr\mappings\spinz3max.json --host 0.0.0.0 --port 8099
```

Bind **`--host 0.0.0.0`** (not the `127.0.0.1` default) so the forwarded
connection from the Kestrel container is accepted, and open the inbound port in
Windows Firewall — scoped to private/docker source ranges, never `any`:

```powershell
netsh advfirewall firewall add rule name=glance-8099 dir=in action=allow `
    protocol=TCP localport=8099 `
    remoteip=10.0.0.0/8,172.16.0.0/12,192.168.0.0/16,20.20.20.0/24
```

> glance's control routes (`/click`, `/key`, `/sequence`, `/act_verify`) inject
> real mouse+keyboard into this desktop and the server has **no auth**, so
> `0.0.0.0` is an **unauthenticated remote-input surface**. The firewall scope
> above + the VM publishing nothing to the host beyond loopback is adequate for
> a trusted lab only; add a shared-secret token before any wider exposure.

### The guest-side scripts (run them, don't type the above by hand)

The build/firewall/serve steps are packaged as PowerShell scripts on the share
(`\\host.lan\Data\research\windows-docker\oem\`). Run from an **elevated**
PowerShell (the firewall rule needs admin; the serve itself does not):

```powershell
# first time / after a source change: robocopy source from the share into
# %USERPROFILE%\glance-src, build the glance CLI (Release, MSVC, OpenCV from
# C:\tools\opencv), add the firewall rule, then serve on 0.0.0.0:8099
powershell -ep bypass -file \\host.lan\Data\research\windows-docker\oem\build-and-serve.ps1 -Port 8099

# glance.exe already built: locate it under %USERPROFILE%\glance-src (or
# C:\glance-src), put the OpenCV bin on PATH, firewall + serve on 0.0.0.0:8099
powershell -ep bypass -file \\host.lan\Data\research\windows-docker\oem\serve-glance-net.ps1 -Port 8099
```

Both default `-Mapping` to the ACR `spinz3max.json` on the share and
`-RemoteIp` to the private/docker ranges above; both end in
`glance.exe serve --mapping <...> --host 0.0.0.0 --port <Port>`. Companion
scripts in the same dir: `install-toolchain.ps1` / `install.bat` (VS BuildTools,
CMake, OpenCV via choco), `install-acr.ps1`, `build-glance.ps1` (build only),
`set-fw.ps1` (firewall only), `diag-glance.ps1` (reachability diagnostics).

### 1b. Linux (dev build + offline replay host)

```sh
cmake -B glance/build -S glance -DCMAKE_BUILD_TYPE=Release
cmake --build glance/build -j$(nproc)
glance/build/glance serve --package acr:spinz3max        # 127.0.0.1:8000
```

The X11 control backend needs `libx11-dev libxext-dev libxtst-dev` at build
time and a real display (`DISPLAY=:0`) to inject input; without them control
degrades to the null backend. Use the Linux build for development, `ctest`, and
as the host for the offline replay proof (§5A).

### The glance CLI (both platforms)

```
glance serve [--package SPEC | --mapping FILE] [--host H] [--port N]
```

Defaults: host `127.0.0.1`, port `8000`. `SPEC` is a package name, optionally
with a mapping (`acr`, `acr:spinz3max`, `acr:6max`); the default package is
`acr`. The ACR package ships `acr:spinz3max` (Spin&Go, 3-max, VM-calibrated)
and `acr:6max` (6-max cash). `glance-server <mapping.json> [port]` is the compat
entry point (`= glance serve`). More packages install with `glance pkg install
DIR|GIT-URL`; `glance pkg list` shows what is installed.

### HTTP surface Kestrel uses

| Route | Method | What it does | Reply |
|-------|--------|--------------|-------|
| `/grab` | POST | Grab the mapped window, parse it fresh | `{table_found, state:{…}}` |
| `/state` | GET | The last state glance built (no new grab) | the bare `state` object |
| `/capture` | POST (image bytes) | Parse a client-supplied frame (no screen grab) | the bare `state` object |
| `/act_verify` | POST | Inject a move, re-grab, verify the effect | `{acted, recaptured, verify?}` |
| `/click` `/key` `/sequence` | POST | Lower-level input injection | per-route |
| `/health` `/info` `/packages` | GET | Status, active mapping, installed packages | JSON |

Live table play uses `/grab` (fresh read per poll) + `/act_verify` (the closed
act→observe→confirm loop). The flat `/state` GET is for replay/harness setups
where a driver POSTs frames to `/capture` or a server serves the frames
directly. See `docs/openapi.yaml` for the full schema.

---

## 2. Get & run Kestrel

Kestrel runs as `kestreld` (a sibling project; on the lab it lives in the
`<kestrel-container>` Docker container, binary at `/opt/kestrel/bin/kestreld`).
Two commands matter here:

```sh
# validate a connector against the running engine
kestreld check <connector.yaml>

# play N hands through a connector
kestreld play <connector.yaml> --out <dir> --hands N \
    --model <model-dir> --pack <pack-dir> --db off --solver none
```

`--out` is required. `--model` points at a 9-max model folder (the proof used
`/data/kestrel/models/nm46`), `--pack` at the solve pack (`/data/pack`).
`--db off --solver none` keep a run self-contained (no database, no live
solver). The structured connectors below drive the `structured` codec, which
plays any 2–9-handed table with a 9-max model.

> Keep the connector files valid against each new Kestrel release with
> `kestreld check` (per `AGENTS.md`).

---

## 3. The connector files (`research/kestrel/`)

A connector is a YAML file mapping glance's HTTP reply onto the fields
Kestrel's codec expects (`transport.base_url`, `routes`, and `fields:` JSON
pointers). Pick by how glance is serving and what you are doing:

| File | For | base_url | state route | Key pointers it maps |
|------|-----|----------|-------------|----------------------|
| `glance-table.yaml` | **Live** structured table play (2→MTT), snapshot only | `http://127.0.0.1:8000/` | `POST /grab` | `players.stack: /state/seats/*/stack` (current), `button`, `to_act`, `hole`, `board`, `pot` |
| `glance-table-actionlog.yaml` | **Live** structured play that can **complete** hands | `http://127.0.0.1:8000/` | `POST /grab` | adds `hand: /state/hand_id`, `actions: /state/actions`, `players.stack: /state/seats/*/start_stack` (pre-blind) |
| `glance-table-replay-actionlog.yaml` | **Offline** replay/harness proof (flat `/state`) | `http://172.19.0.1:8099/` | `GET /state` | flat `hand: /hand_id`, `actions: /actions`, `players.stack: /start_stack` |
| `glance-table-replay.yaml` | Offline replay, snapshot only (flat `/state`) | docker-bridge gateway | `GET /state` | flat snapshot pointers |
| `glance.yaml` | Heads-up only, Slumbot/acpc shape | `http://127.0.0.1:8000/` | `POST /new_hand` + `/act` | `codec: acpc`; `hole`, `board`, `action` string, session token |

Why the action-log variant exists: the structured codec rebuilds each hand
from an **action history + pre-blind stacks**, and counts a hand only when a
**hand id changes** between hands. A pure snapshot (`glance-table.yaml`) polls
cleanly but completes **0 hands** — nothing to reconstruct, no boundary to
count. `glance-table-actionlog.yaml` wires the three pieces glance's
`HandTracker` now emits (`hand_id`, `actions`, per-seat `start_stack`), which
is what lets Kestrel complete hands. Use it for live structured play; use
plain `glance-table.yaml` only if you explicitly want snapshot-only behaviour.

The `fields:` pointers differ by shape: the live `/grab` reply wraps the table
under `state:` (so pointers are `/state/...`), while the flat `/state` GET
reply has no wrapper (pointers are `/...`). That is the only difference between
`glance-table-actionlog.yaml` and `glance-table-replay-actionlog.yaml`.

glance's native control plane is **tokenless** (`no session:` block). Before
exposing glance beyond a trusted lab, add a shared-secret token to its control
routes and set it in the connector's `transport.headers` — never commit the
value; read it from `.secrets/`.

---

## 4. Connecting them across Docker

Kestrel runs in a container; glance runs either on the lab **host** or inside
the Windows **VM** guest. The container cannot reach `127.0.0.1` on the host —
it reaches out over its bridge network:

- **glance on the host** → Kestrel reaches it at the bridge **gateway**,
  `http://<gateway>:<port>/` (e.g. `172.19.0.1:8099`, the `kestrel_default`
  gateway = the lab host).
- **glance in the VM guest** → the VM container is joined to Kestrel's network
  with `docker network connect`; dockur's `QEMU_DNAT` then forwards
  `<vm-ip>:<port>` to the guest, so Kestrel reaches it at `http://<vm-ip>:<port>/`.

### One command: `glance-net-setup.sh`

Run on the lab host from the repo root. It auto-detects the Kestrel container
(prefers `kestrel-kestrel-1`), resolves its network + gateway, optionally joins
the VM, computes the `base_url`, renders a connector from a template with that
`base_url` substituted, registers it in Kestrel's connectors dir, and runs
`kestreld check`. It never prints the Kestrel token and never starts glance.

```sh
# glance in the VM guest; join it to Kestrel's net and register a /grab connector
research/kestrel/glance-net-setup.sh up --glance vm --port 8099 --connector grab

# glance on the lab host (DISPLAY=:0); register against the bridge gateway
research/kestrel/glance-net-setup.sh up --glance host --port 8099 --connector grab

# just show what would be used (net, gateway, vm ip, resolved base_url, reachability)
research/kestrel/glance-net-setup.sh status --glance vm --port 8099

# undo: unjoin the VM from Kestrel's network
research/kestrel/glance-net-setup.sh down
```

`--connector grab` renders `glance-table.yaml`, `--connector replay` renders
`glance-table-replay.yaml`, `--connector none` only does the networking. A
reachability probe of `000/connect=0` means glance is not serving yet — bring
up the glance half.

### Windows-guest ↔ Kestrel-container networking (dockur/QEMU)

The Windows VM itself runs as a Docker container (`glance-winvm`). dockur's
`QEMU_DNAT` iptables chain `RETURN`s only the ports dockur owns (5900 VNC,
8006 web viewer, 139/445 SMB) and **DNATs every other port straight to the
Windows guest** — so once the VM container sits on Kestrel's network, Kestrel
reaching `<vm-container-ip>:8099` lands on the guest's glance.

Put the VM container on Kestrel's network (reversible):

```sh
docker network connect <kestrel-network> glance-winvm      # VM gets an IP on that net
# ... and when done:
docker network disconnect <kestrel-network> glance-winvm
```

`glance-net-setup.sh up --glance vm` automates exactly this: it joins the VM to
Kestrel's network, reads the IP the VM now holds there, resolves
`base_url = http://<vm-ip>:8099/`, registers a connector pointed at it, and runs
`kestreld check` (`down` disconnects). The guest half — building and serving
`glance.exe` on `0.0.0.0:8099` with the firewall opened — is the `.ps1` scripts
in §1a (`build-and-serve.ps1` / `serve-glance-net.ps1`).

---

## 5. End-to-end quickstart

### A. Offline proof first (no live table, no real money)

The safest way to confirm the whole pipeline — connector shape, networking,
and Kestrel actually completing hands — is the replay harness in
`research/kestrel/actionlog-proof/`. It serves glance-**shaped** `/state`
frames to the real `kestreld`:

```sh
# on the lab host: serve the frames on 0.0.0.0:8099
python3 research/kestrel/actionlog-proof/replay_server.py 8099 &

# hand the replay connector to Kestrel and validate it
docker cp research/kestrel/glance-table-replay-actionlog.yaml <kestrel-container>:/tmp/conn.yaml
docker exec <kestrel-container> /opt/kestrel/bin/kestreld check /tmp/conn.yaml

# play it
docker exec <kestrel-container> /opt/kestrel/bin/kestreld play /tmp/conn.yaml \
    --out /tmp/aout --hands 5 \
    --model <model-dir> --pack <pack-dir> --db off --solver none
```

Expected: `{"hands":5,"off_tree":0,"errors":0,"outages":0}` — `hands > 0` with
`off_tree:0` means every spot was reconstructed cleanly from the action log.
(The replay connector's `base_url` is `http://172.19.0.1:8099/`, the
`kestrel_default` bridge gateway; adjust if your Kestrel network's gateway
differs — `glance-net-setup.sh status` prints it.) Full writeup and results in
`research/kestrel/actionlog-proof/README.md`.

### B. Live table

1. Start glance serving the ACR package with a table anchored (host or VM):
   `glance serve --package acr:spinz3max` (host) or the `.ps1` scripts (VM).
2. Wire the network and register the live connector:
   `research/kestrel/glance-net-setup.sh up --glance <vm|host> --port 8099 --connector grab`
   — or hand Kestrel `glance-table-actionlog.yaml` directly (edit its
   `base_url` to the resolved address) and `kestreld check` it.
3. Play:
   `kestreld play glance-table-actionlog.yaml --out sessions/glance --hands N --model <model-dir> --pack <pack-dir> --db off --solver none`.

Kestrel polls `/grab`, and on its turn calls `/act_verify`; glance resolves the
move to a mapping button (sizing a raise via the bet box first) and verifies
the effect from the next grab.

---

## 6. Troubleshooting

- **`kestreld check` fails** — connector/`base_url` mismatch or the file is not
  world-readable in the container. `glance-net-setup.sh` chmods the registered
  file to 644; a hand-copied one may land 600 and `play` reports "bad file".
  Re-run `status` to confirm the resolved `base_url` and reachability.
- **Reachability probe `000/connect=0`** — glance is not serving at that
  address yet. Start the glance half; confirm the VM is joined (`status` shows a
  `vm_ip_on_net`), and that the guest firewall rule is in place.
- **Clicks do nothing / `/act_verify` is a silent no-op** — glance's control
  backend has no display. On the host, serve with `DISPLAY=:0` set (an empty
  `DISPLAY` in an ssh shell makes injected clicks no-ops and typing fail with a
  `no_display` error — not a bug). In the VM, serve inside the interactive
  desktop session.
- **Kestrel polls cleanly but completes `hands:0`** — you are on
  `glance-table.yaml` (snapshot only). Switch to `glance-table-actionlog.yaml`
  so the codec gets `hand_id` + `actions` + pre-blind `start_stack`.
- **Tokenless plane** — glance's control routes have no auth. Keep it on the
  firewall-scoped lab network; before wider use add a shared secret (sourced
  from `.secrets/`, never committed) to both glance and the connector headers.
