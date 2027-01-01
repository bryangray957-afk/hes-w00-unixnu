#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Minimal fixture for syntax and cell checking only.
cat > "$tmp/test.dts" <<'DTS'
/dts-v1/;
/ {
    #address-cells = <2>;
    #size-cells = <2>;
    qupv3_se2_spi: spi {
        #address-cells = <1>;
        #size-cells = <0>;
    };
};
/include/ "hes.dtsi"
/include/ "touch.dtsi"
DTS
dtc -i dts -I dts -O dtb -o "$tmp/test.dtb" "$tmp/test.dts"
test "$(fdtget "$tmp/test.dtb" /wlan status)" = disabled
test "$(fdtget "$tmp/test.dtb" /spi/honor_thp@0 status)" = disabled
test "$(fdtget -tx "$tmp/test.dtb" /reserved-memory/splash@fc800000 reg)" = '0 fc800000 0 2b00000'
echo 'HES fragment checks passed'
