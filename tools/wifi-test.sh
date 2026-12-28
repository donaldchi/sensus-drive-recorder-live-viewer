#!/bin/bash
# Which Wi-Fi networks does the car list? Broadcasts test networks one after another, each for a while, then goes back to the old Wi-Fi.
#   tools/wifi-test.sh [seconds for each, default 100]        run it on a laptop next to the car; it has no internet meanwhile
# Nobody can use the networks: the password is random, and no addresses are given out.
T=${1:-100}
IF=$(nmcli -t -f DEVICE,TYPE dev | awk -F: '$2=="wifi"{print $1; exit}')
OLD=$(nmcli -g GENERAL.CON-UUID dev show "$IF")
PW=$(head -c 12 /dev/urandom | base64 | tr -d '+/=')
back() { trap - EXIT INT TERM; nmcli con del wifi-test >/dev/null 2>&1; [ -n "$OLD" ] && nmcli -w 25 con up uuid "$OLD" >/dev/null 2>&1 || nmcli -w 25 dev connect "$IF" >/dev/null 2>&1; echo "$(date +%T) finished, back on the old Wi-Fi"; }
trap back EXIT; trap 'exit 1' INT TERM
show() { # name band channel
  nmcli con del wifi-test >/dev/null 2>&1
  nmcli con add save no type wifi con-name wifi-test ifname "$IF" autoconnect no ssid "$1" 802-11-wireless.mode ap 802-11-wireless.band "$2" 802-11-wireless.channel "$3" \
    802-11-wireless-security.key-mgmt wpa-psk 802-11-wireless-security.proto rsn 802-11-wireless-security.pairwise ccmp 802-11-wireless-security.group ccmp 802-11-wireless-security.pmf 1 802-11-wireless-security.psk "$PW" \
    ipv4.method manual ipv4.addresses 10.77.0.1/24 ipv6.method disabled >/dev/null || return
  if nmcli -w 20 con up wifi-test >/dev/null; then echo "$(date +%T) $1 is up: $(iw dev "$IF" info | grep -E 'type|channel' | tr -s '\t\n' '  ')"; sleep "$T"; else echo "$(date +%T) $1 DID NOT START"; fi
}
show TEST-A-24GHZ bg 6
show TEST-B-CH36 a 36
show TEST-C-CH149 a 149
