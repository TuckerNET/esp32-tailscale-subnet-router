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

/* Initialise SPI + W5500, create the netif and start the DHCP client.
 * Call once, after esp_netif_init() and esp_event_loop_create_default().
 * `hostname` (may be NULL) goes out in DHCP option 12. */
esp_err_t eth_uplink_start(const char *hostname);

/* The Ethernet netif, or NULL if not started. */
esp_netif_t *eth_uplink_netif(void);

/* The active uplink netif: the Ethernet netif when running wired, otherwise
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
