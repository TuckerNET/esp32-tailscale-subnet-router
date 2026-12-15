/* Network mode selection: which interface is the uplink, and what WiFi does.
 *
 *  NET_MODE_DEFAULT  WiFi STA is the uplink, softAP serves clients (the
 *                    original behaviour; no Ethernet hardware needed).
 *  NET_MODE_WIRED    Ethernet (W5500) is the uplink. WiFi follows a policy:
 *                      WIFI_POLICY_OFF        radio never initialised
 *                      WIFI_POLICY_STATUS_AP  softAP up for the web UI only;
 *                                             no NAPT, no forwarding
 *                      WIFI_POLICY_FULL_AP    softAP is a NAT router behind
 *                                             the Ethernet uplink
 *
 * In default mode the W5500 can also serve as a LAN port ("eth_lan" in NVS):
 * wired clients get 192.168.5.0/24 from a DHCP server and share the WiFi uplink
 * through NAPT.
 *
 * The mode and policy live in NVS ("net_mode", "wifi_pol", "eth_lan"). Two
 * one-shot RTC overrides last for exactly one boot:
 *   - "default once": recovery (BOOT held 5 s, no DHCP lease after 3 min);
 *   - "wired once":  the web UI's "use Ethernet as WAN until next reboot"
 *                    switch; runs wired mode with a full (router) AP.
 * They survive esp_restart() but not a power cycle, and are consumed at the
 * next boot, so any later reboot returns to the saved settings.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NET_MODE_DEFAULT = 0,
    NET_MODE_WIRED   = 1,
} net_mode_t;

typedef enum {
    WIFI_POLICY_OFF       = 0,
    WIFI_POLICY_STATUS_AP = 1,
    WIFI_POLICY_FULL_AP   = 2,
} wifi_policy_t;

/* Read NVS + the RTC one-shot override. Call early in app_main, after
 * nvs_flash_init(). */
void net_mode_init(void);

/* What this boot is actually running. */
net_mode_t    net_mode_effective(void);
wifi_policy_t net_mode_wifi_policy(void);   /* only meaningful when wired */
bool          net_mode_is_wired(void);
bool          net_mode_wifi_enabled(void);  /* radio is initialised this boot */
bool          net_mode_ap_forwards(void);   /* softAP gets NAPT (router role) */

/* What NVS says (may differ from effective if an override is active). */
net_mode_t    net_mode_saved_mode(void);
wifi_policy_t net_mode_saved_policy(void);
bool          net_mode_override_active(void);
bool          net_mode_once_wired(void);    /* running a one-shot wired boot */
bool          net_mode_eth_lan_enabled(void); /* default mode + W5500 as LAN */
bool          net_mode_usb_net_enabled(void); /* USB-C as a network port (normal boots only) */
bool          net_mode_saved_usb_net(void);
bool          net_mode_saved_eth_lan(void);

/* Persist a new saved mode/policy. Takes effect on the next boot. */
int net_mode_save(net_mode_t mode, wifi_policy_t policy, bool eth_lan, bool usb_net);

/* Reboot into NET_MODE_DEFAULT for one boot only. Does not return. */
void net_mode_reboot_default_once(const char *why);

/* Reboot into wired mode (Ethernet WAN + full AP) for one boot only. Does not
 * return. */
void net_mode_reboot_wired_once(void);

/* Start the recovery supervisor (BOOT-button hold, DHCP timeout, override
 * idle timeout). Safe to call in any mode; does nothing useful in default
 * mode without an override. */
void net_mode_start_supervisor(void);

#ifdef __cplusplus
}
#endif
