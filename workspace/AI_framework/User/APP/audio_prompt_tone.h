/**
 ****************************************************************************************************
 * @file        audio_prompt_tone.h
 * @brief       耳机提示音生成与混合接口。
 *
 * @details
 * 提示音只进入 TX 发送路径，不进入 RX 原始录音或离线处理数据。
 ****************************************************************************************************
 */

#ifndef __AUDIO_PROMPT_TONE_H
#define __AUDIO_PROMPT_TONE_H

#include <stdint.h>

typedef struct
{
    uint32_t phase;
    uint32_t phase_increment;
    uint32_t remaining_frames;
    uint32_t duration_frames;
    volatile uint8_t pending;
} audio_prompt_tone_t;

/** @brief 初始化提示音频率、相位步长和状态。 */
void audio_prompt_tone_init(audio_prompt_tone_t *tone, uint32_t sample_rate);

/** @brief 请求一次提示音；主循环调用，只在下一个 TX 块边界启动。 */
void audio_prompt_tone_request(audio_prompt_tone_t *tone);

/** @brief 将正在播放的提示音混合进一个 TX PCM 块。 */
void audio_prompt_tone_process(audio_prompt_tone_t *tone,
                               int16_t *block,
                               uint32_t frame_count,
                               uint8_t channels);

#endif
