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
