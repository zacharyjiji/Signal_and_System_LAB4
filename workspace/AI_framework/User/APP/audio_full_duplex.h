/**
 ****************************************************************************************************
 * @file        audio_full_duplex.h
 * @brief       麦克风到耳机的全双工音频接口，包含小黄人变声处理。
 ****************************************************************************************************
 */

#ifndef __AUDIO_FULL_DUPLEX_H
#define __AUDIO_FULL_DUPLEX_H

#include "./SYSTEM/sys/sys.h"

/**
 * @brief  启动连续的麦克风采集、小黄人变声和耳机播放。
 * @note   ES8388 的 ADC 和 DAC 会同时打开。采集得到的 PCM 数据块通过小型软件队列
 *         送到发送 DMA，并在发送前调用独立的小黄人变声模块。
 */
void audio_full_duplex_init(void);

/** @brief 请求切换实时监听降噪；在下一个发送 DMA 块边界生效。 */
void audio_full_duplex_set_realtime_denoise(uint8_t enabled);

/** @brief 请求切换实时小黄人变声；在下一个发送 DMA 块边界生效。 */
void audio_full_duplex_set_realtime_voice_effect(uint8_t enabled);

/** @brief 清空录音队列并开始复制原始接收数据。 */
void audio_full_duplex_capture_start(void);

/** @brief 停止继续复制录音数据；队列中已有数据仍可读取。 */
void audio_full_duplex_capture_stop(void);

/** @brief 从录音队列读取一块 1024 字节原始 PCM；返回 1 表示成功。 */
uint8_t audio_full_duplex_capture_read(uint8_t *block);

/** @brief 判断本次录音是否发生过采集队列溢出；返回 1 表示录音数据已不完整。 */
uint8_t audio_full_duplex_capture_overrun(void);

/** @brief 清空文件播放队列并切换发送源为 SD 文件。 */
void audio_full_duplex_playback_start(void);

/** @brief 停止文件播放，清空积压并恢复实时监听源。 */
void audio_full_duplex_playback_stop(void);

/** @brief 向文件播放队列写入一块 PCM；返回 1 表示成功。 */
uint8_t audio_full_duplex_playback_write(const uint8_t *block);

/** @brief 判断文件播放队列是否已满；返回 1 表示已满。 */
uint8_t audio_full_duplex_playback_full(void);

/** @brief 判断文件播放队列是否为空；返回 1 表示已空。 */
uint8_t audio_full_duplex_playback_empty(void);

/** @brief 请求一次 100 ms 耳机提示音；只在下一个 TX 块边界启动。 */
void audio_full_duplex_prompt_request(void);

#endif
