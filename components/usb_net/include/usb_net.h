/* USB network port — makes the ESP32-S3's native USB-C port show up on a host
 * (PC, Mac, Linux box, maybe a phone) as a USB Ethernet adapter (CDC-NCM).
 *
 * The firmware side is an esp_netif with a static address and a DHCP server,
 * so the host gets an address, DNS and a default route through this device.
 * It behaves like the Ethernet LAN port: NAPT onto the uplink, the same ACL
 * hooks, and the subnet is advertised to the tailnet.
 *
 * The native USB pins are shared with USB-Serial/JTAG, so once this runs the
 * port no longer offers flashing or console. The firmware only starts it on a
 * normal boot (never in a recovery boot).
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "esp_netif.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USB_NET_DEFAULT_IP    "192.168.6.1"
#define USB_NET_DEFAULT_MASK  "255.255.255.0"

/* Install the USB device stack with one NCM interface and create the netif
 * (192.168.6.1/24, DHCP server). Call once, after esp_netif_init() and
 * esp_event_loop_create_default(). */
esp_err_t usb_net_start(void);

/* The USB netif, or NULL if not started. */
esp_netif_t *usb_net_netif(void);

/* True while a host has the network interface active. */
bool usb_net_host_active(void);

#ifdef __cplusplus
}
#endif
