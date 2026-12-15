# USB-C as a network port (side branch, draft)

**Status: compiles for esp32-s3, not tested on hardware.** Lives on the
`usb-net-ncm` branch, on top of `wired-ethernet-mode`.

The ESP32-S3's native USB port can present itself to a host as a USB Ethernet
adapter (CDC-NCM, via Espressif's `esp_tinyusb`). Plug the board into a
laptop and the laptop gets a network link to it.

## What it does

* Network tab -> "Use the USB-C port as a network port", then reboot.
* The device side is `192.168.6.1/24` with a DHCP server. The host gets an
  address, a DNS server and a default route through the device.
* Same treatment as the Ethernet LAN port: NAPT onto whichever uplink is
  active (WiFi, or Ethernet in wired mode), the AP ACL chains and MSS
  clamping, and `192.168.6.0/24` is advertised to the tailnet.
* A host on the USB link can therefore reach the tailnet and the internet with
  no WiFi or Ethernet cable on the host side. With WiFi policy "off" or
  "status only" it also works as a wired management link.

## The catch: the port is shared

On the ESP32-S3 the USB-C data pins are shared between USB-Serial/JTAG
(flashing, console) and the USB OTG controller used here. While this feature
runs, the port is a network adapter and nothing else.

* The feature starts only on **normal boots**. Any one-shot override boot
  (BOOT held 5 s, no-lease fallback, "Ethernet WAN until next reboot") leaves
  the USB port alone, so it behaves as before and you can flash from it.
* Boards that have a second USB-C port wired to a UART bridge (CH340/CH343)
  keep flashing and console on that one.
* Full speed only: about 8 Mbit/s usable, which is more than this firmware's
  NAT path delivers anyway.

## Host support

* Linux and macOS use NCM natively.
* Windows 11 should too; Windows 10 needs a driver. Not verified.
* iPhone / iPad: **unverified, treat as an experiment.** iOS has USB Ethernet
  support (Apple's Ethernet adapters, and phone tethering uses NCM in the other
  direction), but I found no confirmed report of a custom NCM device working on
  an iPhone, only unanswered developer-forum questions. If it works, the phone
  should show an Ethernet entry in Settings once it sees the device.

## Build note

`components/usb_net/idf_component.yml` pulls `espressif/esp_tinyusb` ^3.0.1
through the IDF component manager at build time (needs network access to
components.espressif.com). `sdkconfig.defaults` sets
`CONFIG_TINYUSB_NET_MODE_NCM=y`. Cost: about +2.3% of the app partition and
about +6% static RAM (the NCM transfer buffers).

## Hardware test checklist

1. Boot normally, enable the option in the UI, reboot. Serial log (UART port)
   should print `USB NCM up: 192.168.6.1/24`.
2. Plug USB-C into a Linux/macOS machine: a new Ethernet interface appears and
   gets a 192.168.6.x lease.
3. From that machine: ping 192.168.6.1, open the web UI at that address.
4. With the device on WiFi uplink: the host reaches the internet through it.
5. From another tailnet node, reach the host over the advertised
   192.168.6.0/24 route (after approving it in the admin console).
6. Hold BOOT 5 s: the next boot leaves USB alone and the port works for
   flashing again; the boot after that returns to USB networking.
7. Try Windows 11 and, if you like, an iPhone via a USB-C cable.

## Not done

* No PMTU ICMP on this port (MSS clamping and ACLs do apply).
* DHCP lease / reservation / MAC-deny UI is AP-only.
* The subnet is fixed at 192.168.6.0/24.
* USB host mode (the board driving a USB Ethernet dongle) is not implemented.
