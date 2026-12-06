#!/usr/bin/env bash
# glance-net-setup.sh -- wire a glance endpoint to the Kestrel container on the
# lab, so Kestrel can poll glance over Docker networking, and (optionally)
# generate + register a connector pointed at the resolved URL.
#
# Two glance locations are supported:
#   --glance vm    glance runs INSIDE the Windows VM guest (dockur/windows).
#                  The VM container is joined to Kestrel's docker network and
#                  dockur's QEMU_DNAT forwards <vm-ip>:<port> -> the guest, so
#                  Kestrel reaches guest-glance at http://<vm-ip>:<port>/.
#   --glance host  glance runs on the lab HOST (DISPLAY=:0). Kestrel reaches it
#                  at the bridge gateway, http://<gateway>:<port>/.
#
# Everything is idempotent and auto-detected; override with flags/env if needed.
#
# Usage (from the repo root, on the lab host):
#   research/kestrel/glance-net-setup.sh up     [--glance vm|host] [--port 8099] [--connector grab|replay|none] [--name glance-vm]
#   research/kestrel/glance-net-setup.sh status  [--glance vm|host] [--port 8099]
#   research/kestrel/glance-net-setup.sh down                    # unjoin the VM from Kestrel's net
#
# It never prints the Kestrel token. It only touches Docker networking and the
# Kestrel connectors dir; it does not start glance (that is the guest/host half).
set -euo pipefail

# ---- config (auto-detected, override via env) -------------------------------
VM_CONTAINER="${VM_CONTAINER:-glance-winvm}"
# Pick the real Kestrel app container: prefer the compose default
# (kestrel-kestrel-1), else the first RUNNING kestrel-ish container that is
# actually attached to a network (skips network-less siblings like
# kestrel-testplatform-1).
detect_kestrel() {
  if docker inspect kestrel-kestrel-1 >/dev/null 2>&1; then echo kestrel-kestrel-1; return; fi
  local c net
  for c in $(docker ps --format '{{.Names}}' 2>/dev/null | grep -i kestrel); do
    net="$(docker inspect "$c" -f '{{range $k,$v := .NetworkSettings.Networks}}{{$k}} {{end}}' 2>/dev/null)"
    [ -n "${net// /}" ] && { echo "$c"; return; }
  done
}
KESTREL_CONTAINER="${KESTREL_CONTAINER:-$(detect_kestrel)}"
PORT=8099
GLANCE=vm
CONNECTOR=none
CONN_NAME=""
CONNECTORS_DIR="${CONNECTORS_DIR:-/opt/kestrel/share/kestrel/connectors}"
KESTRELD="${KESTRELD:-/opt/kestrel/bin/kestreld}"
# Directory of this script, so the connector templates resolve regardless of CWD.
SELF_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

die() { echo "glance-net-setup: $*" >&2; exit 1; }
have_container() { docker inspect "$1" >/dev/null 2>&1; }

# ---- arg parse --------------------------------------------------------------
[ $# -ge 1 ] || die "need a subcommand: up | status | down"
CMD="$1"; shift || true
while [ $# -gt 0 ]; do
  case "$1" in
    --glance)    GLANCE="$2"; shift 2 ;;
    --port)      PORT="$2"; shift 2 ;;
    --connector) CONNECTOR="$2"; shift 2 ;;
    --name)      CONN_NAME="$2"; shift 2 ;;
    *) die "unknown arg: $1" ;;
  esac
done
case "$GLANCE" in vm|host) ;; *) die "--glance must be vm or host" ;; esac

[ -n "$KESTREL_CONTAINER" ] || die "no Kestrel container found (set KESTREL_CONTAINER=)"
have_container "$KESTREL_CONTAINER" || die "Kestrel container '$KESTREL_CONTAINER' not found"

# Kestrel's first docker network, and that network's gateway.
kestrel_net() {
  docker inspect "$KESTREL_CONTAINER" \
    -f '{{range $k,$v := .NetworkSettings.Networks}}{{$k}}{{"\n"}}{{end}}' 2>/dev/null | head -1
}
NET="$(kestrel_net)"
[ -n "$NET" ] || die "could not resolve Kestrel's docker network"
GATEWAY="$(docker network inspect "$NET" -f '{{range .IPAM.Config}}{{.Gateway}}{{end}}' 2>/dev/null)"

# IP the VM container holds on Kestrel's network (empty until joined).
vm_ip_on_net() {
  docker inspect "$VM_CONTAINER" \
    -f "{{with (index .NetworkSettings.Networks \"$NET\")}}{{.IPAddress}}{{end}}" 2>/dev/null
}

# The base_url Kestrel uses to reach glance for the chosen location.
resolve_base_url() {
  if [ "$GLANCE" = host ]; then
    echo "http://${GATEWAY}:${PORT}/"
  else
    local ip; ip="$(vm_ip_on_net)"
    [ -n "$ip" ] || return 1
    echo "http://${ip}:${PORT}/"
  fi
}

join_vm() {
  have_container "$VM_CONTAINER" || die "VM container '$VM_CONTAINER' not found"
  if [ -z "$(vm_ip_on_net)" ]; then
    docker network connect "$NET" "$VM_CONTAINER"
    echo "joined $VM_CONTAINER to $NET"
  else
    echo "$VM_CONTAINER already on $NET"
  fi
}

# Probe TCP reachability of base_url from inside the Kestrel container (no token).
probe() {
  local url="$1"
  docker exec "$KESTREL_CONTAINER" curl -sS -o /dev/null \
    --connect-timeout 4 -m 8 -w '%{http_code} connect=%{time_connect}s' "$url" 2>/dev/null || true
}

# Render a connector from a template, substituting the base_url, and register it.
register_connector() {
  local base_url="$1" tmpl name
  case "$CONNECTOR" in
    grab)   tmpl="$SELF_DIR/glance-table.yaml";        name="${CONN_NAME:-glance-${GLANCE}}" ;;
    replay) tmpl="$SELF_DIR/glance-table-replay.yaml";  name="${CONN_NAME:-glance-${GLANCE}-replay}" ;;
    none)   return 0 ;;
    *) die "--connector must be grab, replay or none" ;;
  esac
  [ -f "$tmpl" ] || die "connector template not found: $tmpl"
  local tmp; tmp="$(mktemp)"
  # Rewrite the transport base_url AND the connector name so the registered file
  # is self-consistent and uniquely named (not the template's -- two connectors
  # sharing an internal name collide and kestreld rejects them as a bad file).
  sed -E \
    -e "s#^([[:space:]]*)base_url:.*#\1base_url: ${base_url}#" \
    -e "s#^name:.*#name: ${name}#" \
    "$tmpl" > "$tmp"
  grep -q "base_url: ${base_url}" "$tmp" || die "failed to substitute base_url into $tmpl"
  docker cp "$tmp" "${KESTREL_CONTAINER}:${CONNECTORS_DIR}/${name}.yaml"
  rm -f "$tmp"
  # docker cp lands the file mode 600; kestreld (and `play`) must be able to read
  # it, so make it world-readable or `play` reports "bad file".
  docker exec -u root "$KESTREL_CONTAINER" chmod 644 "${CONNECTORS_DIR}/${name}.yaml" 2>/dev/null || true
  echo "registered connector '${name}' -> ${base_url}"
  if docker exec -u root "$KESTREL_CONTAINER" "$KESTRELD" check "${CONNECTORS_DIR}/${name}.yaml" 2>&1 | grep -q ': ok'; then
    echo "kestreld check: OK"
  else
    echo "kestreld check: FAILED (run: docker exec $KESTREL_CONTAINER $KESTRELD check ${CONNECTORS_DIR}/${name}.yaml)"
  fi
}

case "$CMD" in
  up)
    echo "kestrel=$KESTREL_CONTAINER net=$NET gateway=$GATEWAY glance=$GLANCE port=$PORT"
    [ "$GLANCE" = vm ] && join_vm
    base_url="$(resolve_base_url)" || die "VM has no IP on $NET yet (join failed?)"
    echo "base_url (Kestrel -> glance) = $base_url"
    echo "reachability from Kestrel: $(probe "$base_url")   (000/connect=0 => glance not serving yet)"
    register_connector "$base_url"
    ;;
  status)
    echo "kestrel=$KESTREL_CONTAINER net=$NET gateway=$GATEWAY glance=$GLANCE"
    if [ "$GLANCE" = vm ]; then echo "vm_ip_on_net=$(vm_ip_on_net)"; fi
    base_url="$(resolve_base_url || echo '(unresolved)')"
    echo "base_url = $base_url"
    [ "$base_url" != "(unresolved)" ] && echo "probe: $(probe "$base_url")"
    ;;
  down)
    if [ -n "$(vm_ip_on_net)" ]; then
      docker network disconnect "$NET" "$VM_CONTAINER" && echo "disconnected $VM_CONTAINER from $NET"
    else
      echo "$VM_CONTAINER not on $NET"
    fi
    ;;
  *) die "unknown subcommand '$CMD' (up | status | down)" ;;
esac
