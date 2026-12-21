#!/bin/sh
# Disc Albums – Bluetooth helper (A2DP source), launched by the app while the "Audio output" screen
# or a Bluetooth connection is in use. Third-party apps run with the stock Bluetooth services stopped,
# so this script brings up the controller, bluetoothd and BlueALSA, and tears everything down on exit.
#
# Commands (stdin, one per line):  scan | connect <addr> | disconnect <addr>
# Events (stdout, tab separated):  READY | FAIL <why> | INFO <text> | STATE <scanning|pairing|connecting|idle>
#                                  DEV <addr> <paired 0|1> <name> | SCANDONE | LINK <addr or empty> | ERR <step>
export LC_ALL=C
umask 077

say() { printf '%s\t%s\n' "$1" "$2"; }

tmp=$(mktemp -d /tmp/disc-albums-bt.XXXXXX) || { say FAIL tmp; exit 1; }
out=$tmp/out
power=
fw_pid=
bluez_pid=
alsa_pid=

cleanup() {
    trap '' HUP INT TERM
    [ -n "$alsa_pid" ] && kill "$alsa_pid" 2>/dev/null
    [ -n "$bluez_pid" ] && kill "$bluez_pid" 2>/dev/null
    hciconfig hci0 down 2>/dev/null
    [ -n "$fw_pid" ] && kill "$fw_pid" 2>/dev/null
    [ -n "$power" ] && printf '0\n' > "$power"
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 0' HUP INT TERM

# bluetoothctl exits as soon as stdin hits EOF; a FIFO opened read/write never does,
# so --timeout decides how long each command runs.
mkfifo "$tmp/in" || { say FAIL fifo; exit 1; }
ctl() { t=$1; shift; bluetoothctl --timeout "$t" "$@" <> "$tmp/in"; }

start() {
    patch=/lib/firmware/bt_bcm/BCM4343A1_001.002.009.1026.1055.hcd
    [ -r "$patch" ] || { say FAIL firmware; exit 1; }
    if pidof bluetoothd bluealsa brcm_patchram_plus hciattach >/dev/null; then
        say FAIL busy; exit 1
    fi
    for dev in /sys/class/rfkill/rfkill*; do
        [ -r "$dev/type" ] && [ "$(cat "$dev/type")" = bluetooth ] || continue
        case "$(cat "$dev/name")" in hci[0-9]*) continue ;; esac
        power=$dev/state
        break
    done
    [ -n "$power" ] || { say FAIL rfkill; exit 1; }
    printf '0\n' > "$power"; sleep 1
    printf '1\n' > "$power" || { say FAIL power; exit 1; }
    sleep 1
    brcm_patchram_plus --enable_hci --no2bytes --tosleep 200000 --baudrate 3000000 \
        --patchram "$patch" /dev/ttyS0 </dev/null >&2 &
    fw_pid=$!
    n=0
    until hciconfig hci0 up 2>/dev/null && hciconfig hci0 version >/dev/null 2>&1; do
        kill -0 "$fw_pid" 2>/dev/null || { say FAIL loader; exit 1; }
        n=$((n + 1)); [ "$n" -ge 20 ] && { say FAIL controller; exit 1; }
        sleep 1
    done
    /usr/project/bluetoothd -n --noplugin=sap --plugin=a2dp,avrcp --mode=source </dev/null >&2 &
    bluez_pid=$!
    n=0
    until ctl 3 show 2>/dev/null | grep -q '^Controller '; do
        kill -0 "$bluez_pid" 2>/dev/null || { say FAIL bluetoothd; exit 1; }
        n=$((n + 1)); [ "$n" -ge 8 ] && { say FAIL adapter; exit 1; }
        sleep 1
    done
    ctl 3 power on >&2 || { say FAIL poweron; exit 1; }
    # Calidad: solo se activan las opciones que este bluealsa soporte (se ven en su --help).
    #  - forzar 44,1 kHz: casi toda la música es de CD; así no se convierte a 48 kHz (conversión de baja calidad)
    #  - SBC XQ: SBC con más bitrate (≈ el doble), si el parlante lo acepta
    # Se puede desactivar SBC XQ con "bt_sbc_xq=0" en cache/settings.txt.
    opts=""
    bluealsa --help > "$tmp/help" 2>&1
    echo "bluealsa --help:" >&2; cat "$tmp/help" >&2
    grep -q -- '--a2dp-force-audio-cd' "$tmp/help" && opts="$opts --a2dp-force-audio-cd"
    if ! grep -q '^bt_sbc_xq=0' "$(dirname "$0")/cache/settings.txt" 2>/dev/null; then
        grep -q -- '--sbc-quality' "$tmp/help" && opts="$opts --sbc-quality=xq"
    fi
    say INFO "bluealsa$opts"
    # shellcheck disable=SC2086
    bluealsa -S --device=hci0 --profile=a2dp-source --codec=sbc $opts </dev/null >&2 &
    alsa_pid=$!
    say READY ''
}

scan() {
    say STATE scanning
    ctl 9 scan on > "$out" 2>&1
    ctl 3 paired-devices > "$tmp/paired" 2>&1
    ctl 3 devices > "$out" 2>&1
    awk -v OFS='\t' 'FILENAME == ARGV[1] { if ($1 == "Device") p[$2] = 1; next }
        /^Device [[:xdigit:]:]+ / {
            a = $2; sub(/^Device [^ ]+ /, ""); gsub(/[[:cntrl:]\t]/, " ")
            if ($0 == a || $0 ~ /^[[:xdigit:]]{2}-[[:xdigit:]]{2}-/) next      # devices without a name
            print "DEV", a, (p[a] ? 1 : 0), $0
        }' "$tmp/paired" "$out"
    say SCANDONE ''
    say STATE idle
}

connected() { ctl 3 info "$1" > "$out" 2>&1; grep -q 'Connected: yes' "$out"; }

connect() {
    a=$1
    if ! connected "$a"; then
        if ! grep -q 'Paired: yes' "$out"; then
            say STATE pairing
            ctl 25 --agent NoInputNoOutput pair "$a" >&2
            ctl 3 info "$a" > "$out" 2>&1
            grep -q 'Paired: yes' "$out" || { say ERR pair; say STATE idle; return; }
            ctl 3 trust "$a" >&2
        fi
        say STATE connecting
        # un parlante dormido o cambiando de entrada responde "Host is down": se reintenta un par de veces
        n=0
        until ctl 15 connect "$a" >&2; connected "$a"; do
            n=$((n + 1))
            [ "$n" -ge 3 ] && { say ERR connect; say STATE idle; return; }
            sleep 2
        done
    fi
    say LINK "$a"
    say STATE idle
}

disconnect() {
    ctl 5 disconnect "$1" >&2
    say LINK ''
}

start
while read -r cmd arg; do
    case "$arg" in ''|??:??:??:??:??:??) ;; *) continue ;; esac
    case "$arg" in *[!0-9a-fA-F:]*) continue ;; esac
    case "$cmd" in
        scan) scan ;;
        connect) [ -n "$arg" ] && connect "$arg" ;;
        disconnect) [ -n "$arg" ] && disconnect "$arg" ;;
    esac
done
