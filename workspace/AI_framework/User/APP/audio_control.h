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
    AUDIO_CONTROL_EVENT_NONE = 0,          /* 本周期无按键事件。 */
    AUDIO_CONTROL_EVENT_DENOISE_SHORT,     /* 上方按键短按。 */
    AUDIO_CONTROL_EVENT_VOICE_EFFECT_SHORT,/* 下中按键短按。 */
    AUDIO_CONTROL_EVENT_LEFT_SHORT,        /* 左下按键短按。 */
    AUDIO_CONTROL_EVENT_LEFT_LONG,         /* 左下按键长按达到阈值。 */
    AUDIO_CONTROL_EVENT_RIGHT_SHORT        /* 右下按键短按。 */
} audio_control_event_t;

/** @brief 初始化四个板载按键和事件状态。 */
void audio_control_init(uint32_t now_ms);

/** @brief 每 10 ms 扫描一次按键，返回一个短按或长按事件。 */
audio_control_event_t audio_control_scan(uint32_t now_ms);

#endif
