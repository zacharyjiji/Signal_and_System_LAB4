/**
 ****************************************************************************************************
 * @file        audio_prompt_tone.c
 * @brief       非阻塞的 100 ms 耳机提示音。
 ****************************************************************************************************
 */

#include "./APP/audio_prompt_tone.h"

#define AUDIO_PROMPT_FREQ_HZ             1500U
#define AUDIO_PROMPT_DURATION_MS         100U
#define AUDIO_PROMPT_TABLE_SIZE          64U
#define AUDIO_PROMPT_TABLE_SHIFT         26U
#define AUDIO_PROMPT_AMPLITUDE_Q15       3932

/* 64 点正弦表，幅值约为满量程的 12%。 */
static const int16_t s_prompt_sine_q15[AUDIO_PROMPT_TABLE_SIZE] =
{
        0,   3212,   6393,   9512,  12539,  15446,  18204,  20787,
    23170,  25329,  27245,  28898,  30273,  31356,  32137,  32609,
    32767,  32609,  32137,  31356,  30273,  28898,  27245,  25329,
    23170,  20787,  18204,  15446,  12539,   9512,   6393,   3212,
        0,  -3212,  -6393,  -9512, -12539, -15446, -18204, -20787,
   -23170, -25329, -27245, -28898, -30273, -31356, -32137, -32609,
   -32767, -32609, -32137, -31356, -30273, -28898, -27245, -25329,
   -23170, -20787, -18204, -15446, -12539,  -9512,  -6393,  -3212
};

void audio_prompt_tone_init(audio_prompt_tone_t *tone, uint32_t sample_rate)
{
    tone->phase = 0U;
    tone->phase_increment =
        (uint32_t)(((uint64_t)AUDIO_PROMPT_FREQ_HZ << 32U) / sample_rate);
    tone->remaining_frames = 0U;
    tone->duration_frames =
        sample_rate * AUDIO_PROMPT_DURATION_MS / 1000U;
    tone->pending = 0U;
}

void audio_prompt_tone_request(audio_prompt_tone_t *tone)
{
    tone->pending = 1U;
}

void audio_prompt_tone_process(audio_prompt_tone_t *tone,
                               int16_t *block,
                               uint32_t frame_count,
                               uint8_t channels)
{
    uint32_t frame;
    uint8_t channel;

    if (tone->pending)
    {
        tone->pending = 0U;
        tone->phase = 0U;
        tone->remaining_frames = tone->duration_frames;
    }

    if (tone->remaining_frames == 0U)
    {
        return;
    }

    for (frame = 0U;
         frame < frame_count && tone->remaining_frames > 0U;
         frame++)
    {
        uint32_t table_index = tone->phase >> AUDIO_PROMPT_TABLE_SHIFT;
        int32_t tone_sample =
            (s_prompt_sine_q15[table_index] * AUDIO_PROMPT_AMPLITUDE_Q15) >> 15;

        for (channel = 0U; channel < channels; channel++)
        {
            uint32_t index = frame * channels + channel;
            int32_t mixed = (int32_t)block[index] + tone_sample;

            if (mixed > 32767)
            {
                mixed = 32767;
            }
            else if (mixed < -32768)
            {
                mixed = -32768;
            }

            block[index] = (int16_t)mixed;
        }

        tone->phase += tone->phase_increment;
        tone->remaining_frames--;
    }
}
