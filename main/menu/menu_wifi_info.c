#include "about.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_netif_types.h"
#include "esp_wifi.h"
#include "esp_wifi_types_generic.h"
#include "gui_style.h"
#include "icons.h"
#include "lwipopts.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_text.h"
#include "pax_types.h"
#include "wifi_connection.h"

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}}), 1
#else
#define FOOTER_LEFT ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}}), 2
#endif
#define FOOTER_RIGHT NULL, 0

extern bool wifi_stack_get_initialized(void);

static wifi_ap_record_t connected_ap = {0};

static bool get_connection_info(void) {
    bool        radio_initialized = wifi_stack_get_initialized();
    wifi_mode_t mode              = WIFI_MODE_NULL;
    if (radio_initialized && esp_wifi_get_mode(&mode) == ESP_OK) {
        if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
            if (wifi_connection_is_connected() && esp_wifi_sta_get_ap_info(&connected_ap) == ESP_OK) {
                return true;
            }
        }
    }
    return false;
}

static const char* ip6_addr_type_to_string(esp_ip6_addr_type_t type) {
    switch (type) {
        case ESP_IP6_ADDR_IS_UNKNOWN:
            return "Unknown";
        case ESP_IP6_ADDR_IS_GLOBAL:
            return "Global";
        case ESP_IP6_ADDR_IS_LINK_LOCAL:
            return "Link Local";
        case ESP_IP6_ADDR_IS_SITE_LOCAL:
            return "Site Local";
        case ESP_IP6_ADDR_IS_UNIQUE_LOCAL:
            return "Unique Local";
        case ESP_IP6_ADDR_IS_IPV4_MAPPED_IPV6:
            return "IPv4 Mapped IPv6";
        default:
            return "Invalid Type";
    }
}

// The connection details (read once, when the screen opens)
static void fill(pgui_elem_t* text) {
    bool connected = get_connection_info();
    if (!connected) {
        gui_text_add_line(text, "Not connected to a network");
        return;
    }
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(wifi_get_netif(), &ip_info);

    esp_ip6_addr_t ip6[LWIP_IPV6_NUM_ADDRESSES];
    int            ip6_addrs = esp_netif_get_all_ip6(wifi_get_netif(), ip6);

    gui_text_add_line(text, "SSID: %s", connected_ap.ssid);
    gui_text_add_line(text, "BSSID: %02x:%02x:%02x:%02x:%02x:%02x", connected_ap.bssid[0], connected_ap.bssid[1],
                      connected_ap.bssid[2], connected_ap.bssid[3], connected_ap.bssid[4], connected_ap.bssid[5]);
    gui_text_add_line(text, "Channel: %d", connected_ap.primary);
    gui_text_add_line(text, "RSSI: %d dBm", connected_ap.rssi);
    gui_text_add_blank(text);
    gui_text_add_line(text, "IP address: " IPSTR, IP2STR(&ip_info.ip));
    gui_text_add_line(text, "Gateway: " IPSTR, IP2STR(&ip_info.gw));
    gui_text_add_line(text, "Netmask: " IPSTR, IP2STR(&ip_info.netmask));
    if (ip6_addrs > 0) {
        gui_text_add_line(text, "IPv6 addresses:");
        for (int j = 0; j < ip6_addrs; ++j) {
            esp_ip6_addr_type_t ipv6_type = esp_netif_ip6_get_addr_type(&(ip6[j]));
            gui_text_add_line(text, "- %s: " IPV6STR, ip6_addr_type_to_string(ipv6_type), IPV62STR(ip6[j]));
        }
    }
}

void menu_wifi_info(void) {
    gui_theme_t* theme = get_theme();
    pgui_elem_t* text  = gui_text_new(theme->menu.text_font, theme->menu.text_font->default_size,
                                      theme->menu.text_font->default_size + 2);
    if (text != NULL) {
        fill(text);
    }
    menu_run_text(text, ((gui_element_icontext_t[]){{get_icon(ICON_INFO), "WiFi information"}}), 1, FOOTER_LEFT,
                  FOOTER_RIGHT, NULL);
}
