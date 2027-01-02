# Cezanne GM30 FGD transport

Build from this directory with a prepared ACK tree and a separate output.

    bash test.sh
    GKI="$HOME/cannon/gki-6.18.39" FGD_OUT=/tmp/j10-fgd bash build.sh

Manual development only. Protocol 26 has a single owner in init_net.
Registration checks sender identity and port ID. The release notifier
discards a closed owner's port. The header, command indices and custom
calculation tests come from the 4.14 battery_cezanne sources. Supported
reads are battery presence, temperature, USB presence, current sign,
charger state, average current, elapsed boot time and VBAT. The time
source is a boot-time approximation. The four stock customization hooks
use production defaults. Unknown commands return EOPNOTSUPP.

This is incomplete. No configuration-table exchange, event IRQs, external
SOC control, RTC writes or daemon takeover. The module stays out of all
boot images. The saved GM30 cycle importer is a separate function.
