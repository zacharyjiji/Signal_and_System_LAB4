/**
 ****************************************************************************************************
 * @file        audio_session.h
 * @brief       录音、播放和实时监听的应用状态机。
 ****************************************************************************************************
 */

#ifndef __AUDIO_SESSION_H
#define __AUDIO_SESSION_H

#include "./SYSTEM/sys/sys.h"
#include "./APP/audio_control.h"

/** @brief 初始化 SD 卡、文件状态和默认实时算法开关。 */
void audio_session_init(uint32_t now_ms);

/** @brief 将按键事件转换为录音、播放或算法开关操作。 */
void audio_session_handle_event(audio_control_event_t event, uint32_t now_ms);

/** @brief 周期执行录音写盘、离线处理和文件播放队列补充。 */
void audio_session_task(uint32_t now_ms);

#endif
