/**
 ****************************************************************************************************
 * @file        audio_full_duplex.h
 * @brief       麦克风到耳机的全双工音频接口。
 ****************************************************************************************************
 */

#ifndef __AUDIO_FULL_DUPLEX_H
#define __AUDIO_FULL_DUPLEX_H

#include "./SYSTEM/sys/sys.h"

/**
 * @brief  启动连续的麦克风采集和耳机播放。
 * @note   ES8388 的 ADC 和 DAC 会同时打开。采集得到的 PCM 数据块通过小型软件队列
 *         送到 I2S 发送 DMA，不进行任何音频效果处理。
 */
void audio_full_duplex_init(void);

#endif
