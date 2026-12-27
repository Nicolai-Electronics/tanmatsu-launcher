#pragma once

#include "sdkconfig.h"  // The target checks below need it

#if defined(CONFIG_BSP_TARGET_MCH2022) || defined(CONFIG_BSP_TARGET_KAMI)
#define GAMEPAD_UI

#define MCH2022_SYM_A        "\U0001F170"
#define MCH2022_SYM_B        "\U0001F171"
#define MCH2022_SYM_SELECT   "\U0001F174"
#define MCH2022_SYM_HOME     "\U0001F177"
#define MCH2022_SYM_MENU     "\U0001F17C"
#define MCH2022_SYM_START    "\U0001F182"
#define MCH2022_SYM_JOYPRESS "\u2913"

#endif

#if defined(CONFIG_BSP_TARGET_KAMI) || defined(CONFIG_BSP_TARGET_CDC_BADGE)
#define MENU_INPUT_REFRESH_TIMEOUT 30000
#else
#define MENU_INPUT_REFRESH_TIMEOUT 1000
#endif

// Small displays: shorter footer texts, e.g. FOOTER_TEXT("Information", "Info")
#if defined(CONFIG_BSP_TARGET_MCH2022) || defined(CONFIG_BSP_TARGET_KAMI) || defined(CONFIG_BSP_TARGET_HACKADAY2025)
#define FOOTER_TEXT(full, small) small
#else
#define FOOTER_TEXT(full, small) full
#endif

// The "Esc /" in front of "F1 Back" in footers with many F-keys: left out where they don't fit
#if defined(CONFIG_BSP_TARGET_HACKADAY2025)
#define FOOTER_ESC_ITEM {NULL, ""}
#else
#define FOOTER_ESC_ITEM {get_icon(ICON_ESC), "/"}
#endif

// Narrow headers: no text next to the status icons, and shorter titles where needed (HEADER_TITLE())
#if defined(CONFIG_BSP_TARGET_MCH2022) || defined(CONFIG_BSP_TARGET_HACKADAY2025)
#define HEADER_ICON_TEXT false
#else
#define HEADER_ICON_TEXT true
#endif
#if defined(CONFIG_BSP_TARGET_MCH2022)
#define HEADER_TITLE(full, small) small
#else
#define HEADER_TITLE(full, small) full
#endif
