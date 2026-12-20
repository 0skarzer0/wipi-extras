#!/bin/sh
# Sigue a la NetDIMM de la Triforce cuando un juego le cambia la IP.
#
# Mario Kart Arcade GP pone la NetDIMM en 192.168.29.150 al arrancar (aunque LINK esté en OFF), y la web de WiPi,
# que la busca en la IP de dimms.csv (10.0.0.3), dice "No dimms available" hasta apagar y encender.
# Este servicio da a la Raspberry una segunda dirección en el cable (192.168.29.1) y, mientras la NetDIMM conteste
# en la IP nueva, redirige allí todo lo que se mande a la de siempre (DNAT + SNAT de iptables). Así la web, el
# wipiloader y el menú siguen usando 10.0.0.3 sin enterarse. Cuando la NetDIMM vuelve a su IP, quita la redirección.
#
# Uso: dimm_alias.sh [IP_DE_SIEMPRE] [IP_DEL_JUEGO] [DIRECCION_DE_LA_PI/MASCARA] [INTERFAZ]
# Lo instala `install.sh dimm-alias` como servicio dimm-alias.service.

HOME_IP=${1:-10.0.0.3}
ALT_IP=${2:-192.168.29.150}
LOCAL=${3:-192.168.29.1/24}
DEV=${4:-eth0}
LOCAL_IP=${LOCAL%/*}

rules() {   # rules -A|-D
    iptables -t nat "$1" OUTPUT -d "$HOME_IP" -j DNAT --to-destination "$ALT_IP" 2>/dev/null
    iptables -t nat "$1" POSTROUTING -o "$DEV" -d "$ALT_IP" -j SNAT --to-source "$LOCAL_IP" 2>/dev/null
}

stop() { [ "$on" = 1 ] && rules -D; exit 0; }
trap stop INT TERM

# Por si quedaron de una vez anterior
while rules -D; do :; done 2>/dev/null
on=0
echo "Vigilando: $HOME_IP -> $ALT_IP cuando la NetDIMM conteste allí (Pi en $LOCAL por $DEV)"
while :; do
    ip addr add "$LOCAL" dev "$DEV" 2>/dev/null   # se repite por si se reinicia la interfaz
    if fping -q -c1 -t300 "$ALT_IP" 2>/dev/null; then want=1; else want=0; fi
    if [ "$want" != "$on" ]; then
        if [ "$want" = 1 ]; then
            rules -A
            echo "La NetDIMM está en $ALT_IP: lo que vaya a $HOME_IP va allí"
        else
            rules -D
            echo "La NetDIMM ya no está en $ALT_IP: sin redirección"
        fi
        on=$want
    fi
    sleep 2
done
