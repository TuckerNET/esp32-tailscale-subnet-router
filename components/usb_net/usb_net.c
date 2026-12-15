/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_net.h"
#include "usb_net.h"

static const char *TAG = "usb_net";

static esp_netif_t        *s_netif = NULL;
static esp_netif_ip_info_t s_ip;
static volatile bool       s_host_active = false;

/* esp_netif_attach() takes a driver handle that starts with this base. */
typedef struct {
    esp_netif_driver_base_t base;
} usb_glue_t;
static usb_glue_t s_glue;

/* netif -> USB (host bound). Runs in the lwIP thread. TinyUSB copies the
 * frame into its transfer buffer, so the lwIP buffer is free on return. A host
 * that is absent or stalled must not block lwIP for long. */
static esp_err_t usb_netif_transmit(void *h, void *buffer, size_t len)
{
    (void)h;
    if (!s_host_active) return ESP_OK;   /* nobody listening: drop */
    esp_err_t err = tinyusb_net_send_sync(buffer, (uint16_t)len, NULL, pdMS_TO_TICKS(50));
    if (err != ESP_OK) {
        static uint32_t s_drops;
        if ((s_drops++ & 0x3f) == 0) {
            ESP_LOGW(TAG, "tx drop (%s), %lu so far", esp_err_to_name(err), (unsigned long)s_drops);
        }
    }
    return ESP_OK;
}

static void usb_netif_free_rx(void *h, void *buffer)
{
    (void)h;
    free(buffer);
}

/* USB -> netif. Runs in the TinyUSB task. The buffer is only valid during the
 * callback, so copy it for lwIP. */
static esp_err_t usb_rx_cb(void *buffer, uint16_t len, void *ctx)
{
    (void)ctx;
    if (!s_netif || len == 0) return ESP_OK;
    void *copy = malloc(len);
    if (!copy) return ESP_ERR_NO_MEM;
    memcpy(copy, buffer, len);
    esp_err_t err = esp_netif_receive(s_netif, copy, len, copy);
    if (err != ESP_OK) free(copy);
    return err;
}

static void usb_init_cb(void *ctx)
{
    (void)ctx;
    s_host_active = true;
    ESP_LOGI(TAG, "host activated the network interface");
}

static void usb_event_cb(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        ESP_LOGI(TAG, "USB attached");
        break;
    case TINYUSB_EVENT_DETACHED:
        ESP_LOGI(TAG, "USB detached");
        s_host_active = false;
        break;
    case TINYUSB_EVENT_SUSPENDED:
        s_host_active = false;
        break;
    default:
        break;
    }
}

static esp_err_t usb_post_attach(esp_netif_t *netif, esp_netif_iodriver_handle handle)
{
    esp_netif_driver_ifconfig_t cfg = {
        .handle                 = handle,
        .transmit               = usb_netif_transmit,
        .driver_free_rx_buffer  = usb_netif_free_rx,
    };
    ((esp_netif_driver_base_t *)handle)->netif = netif;
    return esp_netif_set_driver_config(netif, &cfg);
}

esp_netif_t *usb_net_netif(void)     { return s_netif; }
bool         usb_net_host_active(void) { return s_host_active; }

esp_err_t usb_net_start(void)
{
    if (s_netif) return ESP_OK;

    /* Two locally administered MACs, derived from the chip's Ethernet MAC but
     * different from it (the W5500 may use that one): one for this device's
     * side of the link, one presented to the host as its adapter address. */
    uint8_t base[6];
    ESP_ERROR_CHECK(esp_read_mac(base, ESP_MAC_ETH));
    uint8_t dev_mac[6], host_mac[6];
    memcpy(dev_mac, base, 6);
    memcpy(host_mac, base, 6);
    dev_mac[0]  |= 0x02;  dev_mac[5]  ^= 0x55;
    host_mac[0] |= 0x02;  host_mac[5] ^= 0xAA;

    /* The NET class must be set up before the stack is installed so the MAC
     * string descriptor is known when the descriptors are built. */
    tinyusb_net_config_t net_cfg = {
        .on_recv_callback = usb_rx_cb,
        .on_init_callback = usb_init_cb,
        .user_context     = NULL,
    };
    memcpy(net_cfg.mac_addr, host_mac, 6);
    esp_err_t err = tinyusb_net_init(&net_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_net_init: %s", esp_err_to_name(err));
        return err;
    }

    esp_netif_inherent_config_t base_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
    base_cfg.flags = (esp_netif_flags_t)(ESP_NETIF_DHCP_SERVER | ESP_NETIF_FLAG_AUTOUP);
    esp_netif_set_ip4_addr(&s_ip.ip,      192, 168, 6, 1);
    esp_netif_set_ip4_addr(&s_ip.gw,      192, 168, 6, 1);
    esp_netif_set_ip4_addr(&s_ip.netmask, 255, 255, 255, 0);
    base_cfg.ip_info      = &s_ip;
    base_cfg.if_key       = "USB_NCM";
    base_cfg.if_desc      = "usb";
    base_cfg.get_ip_event = 0;
    base_cfg.lost_ip_event = 0;

    esp_netif_config_t netif_cfg = {
        .base   = &base_cfg,
        .driver = NULL,
        .stack  = ESP_NETIF_NETSTACK_DEFAULT_ETH,
    };
    s_netif = esp_netif_new(&netif_cfg);
    if (!s_netif) return ESP_ERR_NO_MEM;

    s_glue.base.post_attach = usb_post_attach;
    ESP_ERROR_CHECK(esp_netif_attach(s_netif, &s_glue));
    ESP_ERROR_CHECK(esp_netif_set_mac(s_netif, dev_mac));

    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG(usb_event_cb, NULL);
    err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install: %s", esp_err_to_name(err));
        return err;
    }

    /* There is no link-state event from a USB "PHY": bring the interface up
     * (and start the DHCP server) right away, like a cable that is always
     * plugged in. Frames are dropped until a host activates the interface. */
    esp_netif_action_start(s_netif, NULL, 0, NULL);
    esp_netif_action_connected(s_netif, NULL, 0, NULL);

    ESP_LOGI(TAG, "USB NCM up: " USB_NET_DEFAULT_IP "/24, DHCP server; host MAC %02x:%02x:%02x:%02x:%02x:%02x",
             host_mac[0], host_mac[1], host_mac[2], host_mac[3], host_mac[4], host_mac[5]);
    return ESP_OK;
}
