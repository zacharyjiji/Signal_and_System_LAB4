/**
 ****************************************************************************************************
 * @file        audio_status_indicator.h
 * @brief       使用 DS1 指示录音、处理和错误状态。
 ****************************************************************************************************
 */

#ifndef __AUDIO_STATUS_INDICATOR_H
#define __AUDIO_STATUS_INDICATOR_H

#include "./SYSTEM/sys/sys.h"

typedef enum
{
    AUDIO_STATUS_IDLE = 0,    /* 空闲，DS1 熄灭。 */
    AUDIO_STATUS_RECORDING,   /* 正在录音，DS1 常亮。 */
    AUDIO_STATUS_PROCESSING,  /* 离线处理，DS1 快速闪烁。 */
    AUDIO_STATUS_ERROR        /* SD/文件错误，DS1 三秒慢闪。 */
} audio_status_t;

/** @brief 初始化 DS1 为熄灭状态。 */
void audio_status_indicator_init(uint32_t now_ms);

/** @brief 设置录音、处理、空闲或错误状态。 */
void audio_status_indicator_set(audio_status_t status, uint32_t now_ms);

/** @brief 更新 DS1 的常亮或闪烁状态。 */
void audio_status_indicator_task(uint32_t now_ms);

#endif
