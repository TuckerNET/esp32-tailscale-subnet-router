/* SPDX-License-Identifier: MIT */
#include <string.h>
#include "net_mode.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_params.h"
#include "eth_uplink.h"

static const char *TAG = "net_mode";

#define OVERRIDE_MAGIC        0x5EC0DEF1u   /* default mode, one boot */
#define WIRED_ONCE_MAGIC      0x5EC0DEF2u   /* wired mode, one boot */
#define BOOT_GPIO             GPIO_NUM_0
#define BOOT_HOLD_MS          5000
#define NO_LEASE_TIMEOUT_MS   (3 * 60 * 1000)
#define OVERRIDE_IDLE_MS      (15 * 60 * 1000)

/* Survives esp_restart(); undefined after a power cycle, which is why it is
 * only trusted together with a software-reset reason and the magic value. */
static RTC_NOINIT_ATTR uint32_t s_rtc_override;

static net_mode_t    s_saved_mode   = NET_MODE_DEFAULT;
static wifi_policy_t s_saved_policy = WIFI_POLICY_STATUS_AP;
static net_mode_t    s_eff_mode     = NET_MODE_DEFAULT;
static bool          s_override     = false;
static bool          s_once_wired   = false;
static bool          s_saved_eth_lan = false;
static bool          s_saved_usb_net = false;

extern volatile int connect_count;   /* softAP station count (main.c) */

void net_mode_init(void)
{
    uint8_t v = 0;
    if (nvs_param_get_u8("net_mode", &v) == ESP_OK && v <= NET_MODE_WIRED) {
        s_saved_mode = (net_mode_t)v;
    }
    /* Default policy when unset: status-only AP. Safer than "off" for a first
     * wired boot, because there is always a way back in. */
    if (nvs_param_get_u8("wifi_pol", &v) == ESP_OK && v <= WIFI_POLICY_FULL_AP) {
        s_saved_policy = (wifi_policy_t)v;
    }

    if (nvs_param_get_u8("eth_lan", &v) == ESP_OK) s_saved_eth_lan = (v != 0);
    if (nvs_param_get_u8("usb_net", &v) == ESP_OK) s_saved_usb_net = (v != 0);

    if (esp_reset_reason() == ESP_RST_SW) {
        if (s_rtc_override == OVERRIDE_MAGIC)   s_override = true;
        if (s_rtc_override == WIRED_ONCE_MAGIC) { s_override = true; s_once_wired = true; }
    }
    s_rtc_override = 0;   /* one-shot: consumed whether or not it applied */

    if (s_once_wired)      s_eff_mode = NET_MODE_WIRED;
    else if (s_override)   s_eff_mode = NET_MODE_DEFAULT;
    else                   s_eff_mode = s_saved_mode;
    ESP_LOGI(TAG, "saved mode=%d policy=%d eth_lan=%d, override=%d once_wired=%d -> running mode=%d",
             (int)s_saved_mode, (int)s_saved_policy, (int)s_saved_eth_lan,
             (int)s_override, (int)s_once_wired, (int)s_eff_mode);
}

net_mode_t    net_mode_effective(void)    { return s_eff_mode; }
net_mode_t    net_mode_saved_mode(void)   { return s_saved_mode; }
wifi_policy_t net_mode_saved_policy(void) { return s_saved_policy; }
bool          net_mode_override_active(void) { return s_override; }
bool          net_mode_is_wired(void)     { return s_eff_mode == NET_MODE_WIRED; }

bool net_mode_once_wired(void)      { return s_once_wired; }
bool net_mode_saved_eth_lan(void)   { return s_saved_eth_lan; }
bool net_mode_eth_lan_enabled(void) { return !net_mode_is_wired() && s_saved_eth_lan; }

/* The USB port is shared with USB-Serial/JTAG, so any one-shot override boot
 * (recovery or "Ethernet WAN once") leaves it alone: the port then still works
 * for flashing and console. */
bool net_mode_saved_usb_net(void)   { return s_saved_usb_net; }
bool net_mode_usb_net_enabled(void) { return s_saved_usb_net && !s_override; }

/* A one-shot wired boot is the "Ethernet is WAN, share it over WiFi" case, so
 * it always runs a full (router) AP regardless of the saved wired policy. */
wifi_policy_t net_mode_wifi_policy(void)
{
    return s_once_wired ? WIFI_POLICY_FULL_AP : s_saved_policy;
}

bool net_mode_wifi_enabled(void)
{
    if (!net_mode_is_wired()) return true;
    return net_mode_wifi_policy() != WIFI_POLICY_OFF;
}

bool net_mode_ap_forwards(void)
{
    if (!net_mode_is_wired()) return true;
    return net_mode_wifi_policy() == WIFI_POLICY_FULL_AP;
}

int net_mode_save(net_mode_t mode, wifi_policy_t policy, bool eth_lan, bool usb_net)
{
    if ((int)mode > NET_MODE_WIRED || (int)policy > WIFI_POLICY_FULL_AP) return -1;
    if (nvs_param_set_u8("net_mode", (uint8_t)mode) != ESP_OK) return -1;
    if (nvs_param_set_u8("wifi_pol", (uint8_t)policy) != ESP_OK) return -1;
    if (nvs_param_set_u8("eth_lan", eth_lan ? 1 : 0) != ESP_OK) return -1;
    if (nvs_param_set_u8("usb_net", usb_net ? 1 : 0) != ESP_OK) return -1;
    return 0;
}

void net_mode_reboot_default_once(const char *why)
{
    ESP_LOGW(TAG, "rebooting into default mode for one boot: %s", why ? why : "?");
    s_rtc_override = OVERRIDE_MAGIC;
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

void net_mode_reboot_wired_once(void)
{
    ESP_LOGW(TAG, "rebooting into wired mode (Ethernet WAN) for one boot");
    s_rtc_override = WIRED_ONCE_MAGIC;
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static void supervisor_task(void *arg)
{
    (void)arg;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOOT_GPIO,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);

    uint32_t held_ms = 0, up_ms = 0, idle_ms = 0;
    const uint32_t tick = 100;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(tick));
        up_ms += tick;

        /* BOOT held while running (not at reset: that enters the ROM
         * bootloader). 5 s -> one boot in default mode. */
        if (gpio_get_level(BOOT_GPIO) == 0) {
            held_ms += tick;
            if (held_ms >= BOOT_HOLD_MS && net_mode_is_wired()) {
                net_mode_reboot_default_once("BOOT held 5 s");
            }
        } else {
            held_ms = 0;
        }

        if (net_mode_is_wired()) {
            /* No DHCP lease for 3 minutes: fall back so the box is
             * reachable over WiFi. Only checked once, early. */
            if (up_ms == NO_LEASE_TIMEOUT_MS && !eth_uplink_has_ip()) {
                net_mode_reboot_default_once("no Ethernet DHCP lease after 3 min");
            }
        } else if (s_override && !s_once_wired) {
            /* In a recovery boot with nobody connected to the AP, go back to
             * the saved (wired) mode instead of sitting here forever. */
            if (connect_count > 0) idle_ms = 0; else idle_ms += tick;
            if (idle_ms >= OVERRIDE_IDLE_MS) {
                ESP_LOGW(TAG, "recovery boot idle 15 min, restarting into saved mode");
                esp_restart();   /* override flag not set -> saved mode */
            }
        }
    }
}

void net_mode_start_supervisor(void)
{
    xTaskCreate(supervisor_task, "net_mode_sup", 3072, NULL, 3, NULL);
}
