/* SPDX-License-Identifier: MIT */
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_eth.h"
#include "esp_eth_mac.h"
#include "esp_eth_phy.h"
#include "esp_eth_mac_spi.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_idf_version.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "eth_uplink.h"

static const char *TAG = "eth_uplink";

static esp_netif_t       *s_netif  = NULL;
static eth_role_t         s_role   = ETH_ROLE_WAN;
static esp_netif_ip_info_t s_lan_ip;
static esp_eth_handle_t   s_handle = NULL;
static volatile bool      s_link   = false;
static volatile bool      s_has_ip = false;

static void eth_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == ETH_EVENT) {
        switch (id) {
        case ETHERNET_EVENT_CONNECTED: {
            uint8_t mac[6] = {0};
            if (s_handle) esp_eth_ioctl(s_handle, ETH_CMD_G_MAC_ADDR, mac);
            ESP_LOGI(TAG, "link up, MAC %02x:%02x:%02x:%02x:%02x:%02x",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            s_link = true;
            break;
        }
        case ETHERNET_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "link down");
            s_link = false;
            s_has_ip = false;
            break;
        case ETHERNET_EVENT_START: ESP_LOGI(TAG, "started"); break;
        case ETHERNET_EVENT_STOP:  ESP_LOGI(TAG, "stopped"); s_link = false; break;
        default: break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got IP " IPSTR " gw " IPSTR,
                 IP2STR(&ev->ip_info.ip), IP2STR(&ev->ip_info.gw));
        s_has_ip = true;
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_LOST_IP) {
        ESP_LOGW(TAG, "lost IP");
        s_has_ip = false;
    }
}

esp_netif_t *eth_uplink_netif(void)   { return s_netif; }
eth_role_t   eth_uplink_role(void)    { return s_role; }
esp_netif_t *eth_uplink_lan_netif(void)
{
    return (s_netif && s_role == ETH_ROLE_LAN) ? s_netif : NULL;
}
bool eth_uplink_is_wan(void) { return s_netif && s_role == ETH_ROLE_WAN; }
esp_netif_t *eth_uplink_active_uplink(void)
{
    return eth_uplink_is_wan() ? s_netif : esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
}
bool         eth_uplink_link_up(void) { return s_link; }
bool         eth_uplink_has_ip(void)  { return s_has_ip; }

esp_err_t eth_uplink_start(const char *hostname, eth_role_t role)
{
    if (s_handle) return ESP_OK;
    s_role = role;

    /* GPIO ISR service is shared with other drivers; already-installed is fine. */
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    spi_bus_config_t buscfg = {
        .miso_io_num   = CONFIG_ETH_UPLINK_GPIO_MISO,
        .mosi_io_num   = CONFIG_ETH_UPLINK_GPIO_MOSI,
        .sclk_io_num   = CONFIG_ETH_UPLINK_GPIO_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    spi_host_device_t host = (spi_host_device_t)CONFIG_ETH_UPLINK_SPI_HOST;
    err = spi_bus_initialize(host, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return err;
    }

    spi_device_interface_config_t devcfg = {
        .mode           = 0,
        .clock_speed_hz = CONFIG_ETH_UPLINK_SPI_MHZ * 1000 * 1000,
        .spics_io_num   = CONFIG_ETH_UPLINK_GPIO_CS,
        .queue_size     = 20,
    };

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    eth_w5500_config_t w5500_cfg = ETH_W5500_DEFAULT_CONFIG(host, &devcfg);
#else
    spi_device_handle_t spi = NULL;
    err = spi_bus_add_device(host, &devcfg, &spi);
    if (err != ESP_OK) return err;
    eth_w5500_config_t w5500_cfg = ETH_W5500_DEFAULT_CONFIG(spi);
#endif
    if (CONFIG_ETH_UPLINK_GPIO_INT >= 0) {
        w5500_cfg.int_gpio_num = CONFIG_ETH_UPLINK_GPIO_INT;
    } else {
        w5500_cfg.int_gpio_num = -1;
        w5500_cfg.poll_period_ms = 10;
    }

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr       = 1;
    phy_cfg.reset_gpio_num = CONFIG_ETH_UPLINK_GPIO_RST;

    esp_eth_mac_t *mac = esp_eth_mac_new_w5500(&w5500_cfg, &mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_w5500(&phy_cfg);
    if (!mac || !phy) {
        ESP_LOGE(TAG, "W5500 driver alloc failed (mac=%p phy=%p)", mac, phy);
        return ESP_FAIL;
    }

    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    err = esp_eth_driver_install(&eth_cfg, &s_handle);
    if (err != ESP_OK) {
        /* Typical cause: wiring / no W5500 answering on SPI. */
        ESP_LOGE(TAG, "esp_eth_driver_install: %s (check W5500 wiring)", esp_err_to_name(err));
        return err;
    }

    /* The W5500 has no factory MAC; use the chip's reserved Ethernet MAC. */
    uint8_t mac_addr[6];
    ESP_ERROR_CHECK(esp_read_mac(mac_addr, ESP_MAC_ETH));
    ESP_ERROR_CHECK(esp_eth_ioctl(s_handle, ETH_CMD_S_MAC_ADDR, mac_addr));

    esp_netif_inherent_config_t base_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
    if (role == ETH_ROLE_LAN) {
        /* Static address + DHCP server instead of a DHCP client. The ip_info
         * is copied by esp_netif_new(), but keep it static anyway. */
        base_cfg.flags = (esp_netif_flags_t)(ESP_NETIF_DHCP_SERVER | ESP_NETIF_FLAG_AUTOUP);
        esp_netif_set_ip4_addr(&s_lan_ip.ip,      192, 168, 5, 1);
        esp_netif_set_ip4_addr(&s_lan_ip.gw,      192, 168, 5, 1);
        esp_netif_set_ip4_addr(&s_lan_ip.netmask, 255, 255, 255, 0);
        base_cfg.ip_info = &s_lan_ip;
    }
    esp_netif_config_t netif_cfg = {
        .base   = &base_cfg,
        .driver = NULL,
        .stack  = ESP_NETIF_NETSTACK_DEFAULT_ETH,
    };
    s_netif = esp_netif_new(&netif_cfg);
    if (!s_netif) return ESP_ERR_NO_MEM;
    if (role == ETH_ROLE_WAN && hostname && hostname[0]) esp_netif_set_hostname(s_netif, hostname);

    ESP_ERROR_CHECK(esp_netif_attach(s_netif, esp_eth_new_netif_glue(s_handle)));

    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, eth_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, eth_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_LOST_IP, eth_event_handler, NULL));

    err = esp_eth_start(s_handle);
    ESP_LOGI(TAG, "W5500 started as %s on SPI%d (CS=%d INT=%d RST=%d)",
             role == ETH_ROLE_LAN ? "LAN (192.168.5.1/24, DHCP server)" : "WAN (DHCP client)", (int)host + 1,
             CONFIG_ETH_UPLINK_GPIO_CS, CONFIG_ETH_UPLINK_GPIO_INT, CONFIG_ETH_UPLINK_GPIO_RST);
    return err;
}
