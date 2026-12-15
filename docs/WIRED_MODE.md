# Wired mode (Ethernet uplink)

**Status: draft, compiles for esp32-s3, not yet tested on hardware.**

Adds a second network mode where a W5500 SPI Ethernet controller is the uplink
instead of the WiFi station.

| Setting | Values |
|---|---|
| Uplink (`net_mode` in NVS) | 0 = WiFi (default, unchanged behaviour), 1 = Ethernet |
| WiFi when wired (`wifi_pol`) | 0 = off (radio never initialised), 1 = status-only AP, 2 = full AP (router) |

Both are set on the Network tab ("Wired mode") or `POST /api/netmode`, and apply
at the next boot.

## What each WiFi policy does when wired

* **Off** - `esp_wifi_init()` is never called. Reach the web UI over Ethernet or
  the tailnet.
* **Status-only AP** - softAP is up, but NAPT is not enabled and the AP input hook
  drops every IPv4 packet that is not addressed to the AP's own IP (or the
  limited/subnet broadcast), plus all non-IPv4/ARP frames. A phone can load the
  web UI and nothing else.
* **Full AP** - softAP is a NAT router behind the Ethernet uplink.

## Recovery

* Hold **BOOT for 5 s while running** (not at reset - that enters the ROM
  bootloader): reboots into WiFi mode for **one boot**.
* **No DHCP lease for 3 minutes** in wired mode: same one-boot fallback.
* The one-shot override lives in RTC memory. It survives that restart, is cleared
  when consumed, and does not survive a power cycle. A recovery boot with no AP
  client for 15 minutes restarts back into the saved mode.

## Wiring (Waveshare ESP32-S3-ETH defaults)

W5500 on SPI2: MISO 12, MOSI 11, SCLK 13, CS 14, INT 10, RST 9. Change them under
`Ethernet uplink (W5500 over SPI)` in menuconfig for other boards. On N16R8
modules avoid GPIO 35-37 (octal PSRAM).

## Hardware test checklist

1. Boot wired mode with policy "status-only AP"; confirm the W5500 log line
   `link up` and a DHCP address.
2. Confirm the node appears on the tailnet and the advertised route works.
3. From a phone on the status AP: web UI loads; a ping/HTTP to a LAN host or the
   internet must fail.
4. Policy "off": confirm no SSID is broadcast and the UI is reachable over Ethernet.
5. Unplug Ethernet before boot; confirm fallback to WiFi mode after 3 min.
6. Hold BOOT 5 s; confirm one-boot fallback, then power cycle returns to wired.
7. Policy "full AP": phone on the AP gets internet through Ethernet.

## Not done yet

* Ethernet as the LAN side in default mode (wired clients sharing the WiFi uplink).
* A live "Ethernet = WAN" toggle that reverts on reboot (the one-shot override
  currently only forces default mode).
* SNMP/CLI pages still label the uplink "STA".
