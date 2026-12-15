/* Ethernet uplink — brings up a W5500 SPI Ethernet MAC/PHY and registers it
 * as an esp_netif ("ETH_DEF", lwIP name "en") that runs a DHCP client.
 *
 * The rest of the firmware treats this netif exactly like the WiFi STA
 * uplink: it becomes the default route, IP_EVENT_ETH_GOT_IP kicks off the
 * Tailscale connect task, and the subnet-router / NAPT code forwards through
 * it. Only started when the firmware boots in "wired" network mode.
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

/* How the W5500 port is used.
 *  ETH_ROLE_WAN: DHCP client; this is the uplink (wired network mode).
 *  ETH_ROLE_LAN: static address + DHCP server; wired clients share the WiFi
 *                uplink through NAPT (default mode, "Ethernet LAN port"). */
typedef enum { ETH_ROLE_WAN = 0, ETH_ROLE_LAN = 1 } eth_role_t;

/* Default LAN-role address plan (192.168.5.1/24). */
#define ETH_LAN_DEFAULT_IP    "192.168.5.1"
#define ETH_LAN_DEFAULT_MASK  "255.255.255.0"

/* Initialise SPI + W5500, create the netif and bring it up in `role`.
 * Call once, after esp_netif_init() and esp_event_loop_create_default().
 * `hostname` (may be NULL) goes out in DHCP option 12 (WAN role). */
esp_err_t eth_uplink_start(const char *hostname, eth_role_t role);

/* Role this boot started the port in (valid after eth_uplink_start). */
eth_role_t eth_uplink_role(void);

/* The Ethernet netif when it is the LAN side, else NULL. */
esp_netif_t *eth_uplink_lan_netif(void);

/* True when the Ethernet netif exists and is the uplink. */
bool eth_uplink_is_wan(void);

/* The Ethernet netif (either role), or NULL if not started. */
esp_netif_t *eth_uplink_netif(void);

/* The active uplink netif: the Ethernet netif when it is the WAN, otherwise
 * the WiFi STA netif (may be NULL before WiFi init). Drop-in replacement for
 * esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") wherever "the uplink" is
 * meant. */
esp_netif_t *eth_uplink_active_uplink(void);

/* True while the PHY link is up. */
bool eth_uplink_link_up(void);

/* True once DHCP has handed out an address. */
bool eth_uplink_has_ip(void);

#ifdef __cplusplus
}
#endif
