/**
 ****************************************************************************************************
 * @file        audio_control.h
 * @brief       四个板载按键的非阻塞短按/长按事件。
 ****************************************************************************************************
 */

#ifndef __AUDIO_CONTROL_H
#define __AUDIO_CONTROL_H

#include "./SYSTEM/sys/sys.h"

#define AUDIO_CONTROL_LONG_PRESS_MS     800U

typedef enum
{
    AUDIO_CONTROL_EVENT_NONE = 0,
    AUDIO_CONTROL_EVENT_DENOISE_SHORT,
    AUDIO_CONTROL_EVENT_VOICE_EFFECT_SHORT,
    AUDIO_CONTROL_EVENT_LEFT_SHORT,
    AUDIO_CONTROL_EVENT_LEFT_LONG,
    AUDIO_CONTROL_EVENT_RIGHT_SHORT
} audio_control_event_t;

/** @brief 初始化四个板载按键和事件状态。 */
void audio_control_init(uint32_t now_ms);

/** @brief 每 10 ms 扫描一次按键，返回一个短按或长按事件。 */
audio_control_event_t audio_control_scan(uint32_t now_ms);

#endif
