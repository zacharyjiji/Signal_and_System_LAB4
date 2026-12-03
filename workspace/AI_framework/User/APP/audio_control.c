/**
 ****************************************************************************************************
 * @file        audio_control.c
 * @brief       按键去抖、短按和长按事件识别。
 *
 * @details
 * 每 10 ms 左右调用一次 audio_control_scan()。扫描过程不阻塞，不包含 delay_ms()。
 * 物理按键分配为：KEY0 右下、KEY1 下中、KEY2 左下、WK_UP 上方。
 * 短按在松手后产生一次事件；按住达到 800 ms 时产生一次长按事件。
 ****************************************************************************************************
 */

#include "./APP/audio_control.h"
#include "./BSP/KEY/key.h"

#define AUDIO_CONTROL_KEY_COUNT         4U
#define AUDIO_CONTROL_DEBOUNCE_SAMPLES  2U

typedef struct
{
    uint8_t last_sample;
    uint8_t stable_down;
    uint8_t stable_count;
    uint8_t long_reported;
    uint32_t press_tick;
} audio_control_key_t;

static audio_control_key_t s_keys[AUDIO_CONTROL_KEY_COUNT];

static uint8_t audio_control_key_down(uint8_t index)
{
    /* 板载 KEY0~KEY2 低电平有效，WK_UP 高电平有效。 */
    switch (index)
    {
        case 0U: return (KEY0 == 0) ? 1U : 0U;
        case 1U: return (KEY1 == 0) ? 1U : 0U;
        case 2U: return (KEY2 == 0) ? 1U : 0U;
        default: return (WK_UP == 1) ? 1U : 0U;
    }
}

static audio_control_event_t audio_control_scan_key(uint8_t index,
                                                     uint32_t now_ms)
{
    audio_control_key_t *key = &s_keys[index];
    uint8_t down = audio_control_key_down(index);

    if (down != key->last_sample)
    {
        /* 检测到电平变化，重新累计去抖次数。 */
        key->last_sample = down;
        key->stable_count = 0U;
        return AUDIO_CONTROL_EVENT_NONE;
    }

    if (key->stable_count < AUDIO_CONTROL_DEBOUNCE_SAMPLES)
    {
        key->stable_count++;
    }

    if ((key->stable_count >= AUDIO_CONTROL_DEBOUNCE_SAMPLES)
        && (key->stable_down != down))
    {
        /* 连续采样一致后才确认按下或松开，避免机械抖动重复上报。 */
        key->stable_down = down;

        if (down)
        {
            key->press_tick = now_ms;
            key->long_reported = 0U;
        }
        else if (!key->long_reported && (index <= 3U))
        {
            if (index == 0U)
            {
                return AUDIO_CONTROL_EVENT_RIGHT_SHORT;
            }
            if (index == 1U)
            {
                return AUDIO_CONTROL_EVENT_VOICE_EFFECT_SHORT;
            }
            if (index == 2U)
            {
                return AUDIO_CONTROL_EVENT_LEFT_SHORT;
            }
            return AUDIO_CONTROL_EVENT_DENOISE_SHORT;
        }
    }

    if (key->stable_down && !key->long_reported
        && ((uint32_t)(now_ms - key->press_tick)
            >= AUDIO_CONTROL_LONG_PRESS_MS))
    {
        /* 长按事件只在阈值到达时上报一次。 */
        key->long_reported = 1U;

        if (index == 2U)
        {
            return AUDIO_CONTROL_EVENT_LEFT_LONG;
        }
    }

    return AUDIO_CONTROL_EVENT_NONE;
}

void audio_control_init(uint32_t now_ms)
{
    uint8_t index;

    key_init();

    for (index = 0U; index < AUDIO_CONTROL_KEY_COUNT; index++)
    {
        s_keys[index].last_sample = audio_control_key_down(index);
        s_keys[index].stable_down = s_keys[index].last_sample;
        s_keys[index].stable_count = AUDIO_CONTROL_DEBOUNCE_SAMPLES;
        s_keys[index].long_reported = 0U;
        s_keys[index].press_tick = now_ms;
    }
}

audio_control_event_t audio_control_scan(uint32_t now_ms)
{
    audio_control_event_t event;
    uint8_t index;

    for (index = 0U; index < AUDIO_CONTROL_KEY_COUNT; index++)
    {
        event = audio_control_scan_key(index, now_ms);

        if (event != AUDIO_CONTROL_EVENT_NONE)
        {
            return event;
        }
    }

    return AUDIO_CONTROL_EVENT_NONE;
}
