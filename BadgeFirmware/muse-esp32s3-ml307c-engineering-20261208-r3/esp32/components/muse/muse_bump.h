#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sdkconfig.h"
#if CONFIG_HOMEHUB_DEV_BUILD && CONFIG_MUSE_BOARD_WAVESHARE_S3_175C && CONFIG_MUSE_MOTION_GESTURES && CONFIG_WOFI_WEB_CONSOLE && __has_include("../../build-local/wofi_test.h")
#include "../../build-local/wofi_test.h"
#if WOFI_TEST_SWAP_BUMP
#define MUSE_BUMP_ENABLED 1
// The UI owns arming and consumption. Only the input task samples the IMU.
void muse_bump_arm(bool armed);
bool muse_bump_armed(void);
uint32_t muse_bump_take(void);
// Record contact before LVGL has had time to process the sample.
void muse_bump_touch(uint32_t now);
bool muse_bump_blocked(uint32_t now);
#endif
#endif
