# W5500 module on the Arduino connector of STM32H747I-DISC1, used as network "inet" instead
# of the Ethernet of the board. Executed by root: dsh /etc/w5500.sh
#   SCLK D13 (PK0), MISO D12 (PJ11), MOSI D11 (PJ10), SCSn D10 (PK1), RSTn D8 (PJ5)
# SPI clock is 25 MHz / 2 (clk_divider=1: / 4, for long wires)
modprobe -i SPI 4 0 /dev/spi-w5500 -c mode=0,msb_first=1,clk_divider=0,cs_port=10,cs_pin=1
modprobe -i W5500 0 0 /dev/eth-w5500 -c spi_path=/dev/spi-w5500,reset_port=9,reset_pin=5
initctl stop netmgr
ifconfig inet rm
netmgr --daemon /etc/netmgr-w5500.conf &
