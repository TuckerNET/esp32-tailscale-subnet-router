# Wired mode and the Ethernet port

**Status: draft, compiles for esp32-s3, not yet tested on hardware.**

A W5500 SPI Ethernet controller can be used in two ways:

1. **LAN port (default mode, opt-in).** WiFi stays the uplink; wired clients on
   the Ethernet port get 192.168.5.0/24 from this device and share the WiFi
   uplink through NAPT. Enable "Use the Ethernet port as a LAN port" on the
   Network tab. The same ACL chains as the AP apply; the 192.168.5.0/24 subnet is
   advertised to the tailnet. Pick a different AP/uplink range if your WiFi uplink
   is also 192.168.5.x.
2. **WAN / uplink (wired mode).** Described below.

A third option is a **one-boot switch**: "Use Ethernet as WAN until next reboot"
(Network tab, or `POST /api/netmode/wan_once`). It reboots into wired mode with a
full (router) AP, and the next reboot of any kind returns to the saved settings.

| Setting | Values |
|---|---|
| Uplink (`net_mode` in NVS) | 0 = WiFi (default, unchanged behaviour), 1 = Ethernet |
| Ethernet LAN port (`eth_lan`) | 0 = off (default), 1 = W5500 as LAN port in WiFi mode |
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

In wired mode the network the DHCP lease put the box on is advertised as a subnet
route automatically, and SNAT of subnet-route traffic is on by default (LAN hosts
have no route back to 100.x otherwise). An explicit `ts_snat_sr` setting still wins.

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
8. Wired mode: from another tailnet node, reach a LAN host behind the Ethernet
   uplink (route approved in the admin console).
9. LAN-port option on, WiFi mode: a laptop on the Ethernet port gets
   192.168.5.x, a DNS server and internet via the WiFi uplink.
10. "Use Ethernet as WAN until next reboot": reboots into Ethernet WAN with a
    working AP; a second reboot returns to WiFi mode with the LAN port.
11. With the LAN port on, check the wired client's traffic hits the ACL chains.

## Not done yet

* No PMTU ICMP on the Ethernet LAN port (the AP-only helper sends through the
  AP's own linkoutput); MSS clamping and ACLs do apply.
* DHCP lease/reservation and MAC-deny UI are AP-only; they do not list or block
  Ethernet LAN clients.
* The LAN subnet is fixed at 192.168.5.0/24.
* SNMP/CLI pages still label the uplink "STA".
