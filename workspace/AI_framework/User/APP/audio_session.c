/**
 ****************************************************************************************************
 * @file        audio_session.c
 * @brief       将按键事件、实时监听、录音、离线处理和文件播放连接起来。
 ****************************************************************************************************
 */

#include "./APP/audio_session.h"
#include "./APP/audio_full_duplex.h"
#include "./APP/audio_status_indicator.h"
#include "./APP/audio_storage.h"

#define AUDIO_PLAYBACK_PRELOAD_BLOCKS         8U
#define AUDIO_RECORD_MAX_DURATION_MS          60000U

typedef enum
{
    AUDIO_SESSION_LIVE = 0,
    AUDIO_SESSION_RECORDING,
    AUDIO_SESSION_PROCESSING,
    AUDIO_SESSION_PLAY_RAW,
    AUDIO_SESSION_PLAY_ADVANCED
} audio_session_state_t;

static audio_storage_t s_storage;
static audio_session_state_t s_state;
static uint8_t s_live_denoise_enabled;
static uint8_t s_live_voice_effect_enabled;
static uint8_t s_recording_voice_effect_enabled;
static uint32_t s_record_start_ms;
static uint8_t s_playback_file_done;
static uint8_t s_capture_block[AUDIO_CAPTURE_BLOCK_BYTES];

static void audio_session_stop_playback(uint32_t now_ms)
{
    if (s_state == AUDIO_SESSION_PLAY_RAW
        || s_state == AUDIO_SESSION_PLAY_ADVANCED)
    {
        audio_full_duplex_playback_stop();
        audio_storage_playback_stop(&s_storage);
        s_state = AUDIO_SESSION_LIVE;
        s_playback_file_done = 0U;
        audio_status_indicator_set(AUDIO_STATUS_IDLE, now_ms);
    }
}

/**
 * @brief  从文件预填播放队列，返回 0 表示读文件失败，返回 1 表示可启动播放。
 */
static uint8_t audio_session_fill_playback_queue(uint8_t target_blocks)
{
    uint8_t filled_blocks = 0U;
    audio_storage_play_result_t play_result;

    while ((filled_blocks < target_blocks)
           && !audio_full_duplex_playback_full()
           && !s_playback_file_done)
    {
        play_result = audio_storage_playback_read(&s_storage,
                                                  s_capture_block);

        if (play_result == AUDIO_STORAGE_PLAY_BLOCK)
        {
            if (!audio_full_duplex_playback_write(s_capture_block))
            {
                return 0U;
            }
            filled_blocks++;
        }
        else if (play_result == AUDIO_STORAGE_PLAY_EOF)
        {
            s_playback_file_done = 1U;
        }
        else
        {
            return 0U;
        }
    }

    return 1U;
}

static uint8_t audio_session_start_playback(audio_storage_file_t file,
                                            audio_session_state_t state,
                                            uint32_t now_ms)
{
    if (!audio_storage_exists(&s_storage, file))
    {
        return 0U;
    }

    audio_session_stop_playback(now_ms);

    if (!audio_storage_playback_start(&s_storage, file))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    s_playback_file_done = 0U;

    /*
     * 参考音乐播放器例程，在切换 TX 来源之前预填多个 PCM 块，
     * 避免第一个 DMA 回调读取空队列而输出静音。
     */
    if (!audio_session_fill_playback_queue(AUDIO_PLAYBACK_PRELOAD_BLOCKS))
    {
        audio_full_duplex_playback_stop();
        audio_storage_playback_stop(&s_storage);
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    audio_full_duplex_playback_start();
    s_state = state;
    audio_status_indicator_set(AUDIO_STATUS_IDLE, now_ms);
    audio_full_duplex_prompt_request();
    return 1U;
}

static uint8_t audio_session_start_recording(uint32_t now_ms)
{
    if (s_state == AUDIO_SESSION_RECORDING
        || s_state == AUDIO_SESSION_PROCESSING)
    {
        return 0U;
    }

    audio_session_stop_playback(now_ms);
    s_recording_voice_effect_enabled = s_live_voice_effect_enabled;

    if (!audio_storage_record_start(&s_storage))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    audio_full_duplex_capture_start();
    s_record_start_ms = now_ms;
    s_state = AUDIO_SESSION_RECORDING;
    audio_status_indicator_set(AUDIO_STATUS_RECORDING, now_ms);
    return 1U;
}

static uint8_t audio_session_stop_recording(uint32_t now_ms)
{
    uint8_t failed = 0U;

    audio_full_duplex_capture_stop();

    while (audio_full_duplex_capture_read(s_capture_block))
    {
        if (!audio_storage_record_write(&s_storage,
                                        s_capture_block,
                                        AUDIO_CAPTURE_BLOCK_BYTES))
        {
            failed = 1U;
            break;
        }
    }

    if (!audio_storage_record_stop(&s_storage))
    {
        failed = 1U;
    }

    if (failed
        || !audio_storage_process_start(&s_storage,
                                        s_recording_voice_effect_enabled))
    {
        s_state = AUDIO_SESSION_LIVE;
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    s_state = AUDIO_SESSION_PROCESSING;
    audio_status_indicator_set(AUDIO_STATUS_PROCESSING, now_ms);
    return 1U;
}

void audio_session_init(uint32_t now_ms)
{
    s_state = AUDIO_SESSION_LIVE;
    s_live_denoise_enabled = 1U;
    s_live_voice_effect_enabled = 0U;
    s_recording_voice_effect_enabled = 0U;
    s_record_start_ms = 0U;
    s_playback_file_done = 0U;

    audio_full_duplex_set_realtime_denoise(s_live_denoise_enabled);
    audio_full_duplex_set_realtime_voice_effect(
        s_live_voice_effect_enabled);
    audio_status_indicator_init(now_ms);

    if (!audio_storage_init(&s_storage))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
    }
}

void audio_session_handle_event(audio_control_event_t event, uint32_t now_ms)
{
    if (event == AUDIO_CONTROL_EVENT_DENOISE_SHORT)
    {
        s_live_denoise_enabled = !s_live_denoise_enabled;
        audio_full_duplex_set_realtime_denoise(s_live_denoise_enabled);
        audio_full_duplex_prompt_request();
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_VOICE_EFFECT_SHORT)
    {
        s_live_voice_effect_enabled = !s_live_voice_effect_enabled;
        audio_full_duplex_set_realtime_voice_effect(
            s_live_voice_effect_enabled);
        audio_full_duplex_prompt_request();
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_LEFT_SHORT)
    {
        if (s_state == AUDIO_SESSION_RECORDING)
        {
            if (audio_session_stop_recording(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
        else if (s_state == AUDIO_SESSION_PLAY_RAW)
        {
            audio_session_stop_playback(now_ms);
            audio_full_duplex_prompt_request();
        }
        else if (s_state == AUDIO_SESSION_PLAY_ADVANCED)
        {
            (void)audio_session_start_playback(
                AUDIO_STORAGE_FILE_RAW,
                AUDIO_SESSION_PLAY_RAW,
                now_ms);
        }
        else if (s_state == AUDIO_SESSION_LIVE)
        {
            if (audio_storage_exists(&s_storage, AUDIO_STORAGE_FILE_RAW))
            {
                (void)audio_session_start_playback(
                    AUDIO_STORAGE_FILE_RAW,
                    AUDIO_SESSION_PLAY_RAW,
                    now_ms);
            }
        }
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_LEFT_LONG)
    {
        if (s_state == AUDIO_SESSION_LIVE)
        {
            if (audio_session_start_recording(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_RIGHT_SHORT)
    {
        if (s_state == AUDIO_SESSION_PLAY_ADVANCED)
        {
            audio_session_stop_playback(now_ms);
            audio_full_duplex_prompt_request();
        }
        else if (s_state != AUDIO_SESSION_RECORDING
                 && s_state != AUDIO_SESSION_PROCESSING)
        {
            (void)audio_session_start_playback(
                AUDIO_STORAGE_FILE_ADVANCED,
                AUDIO_SESSION_PLAY_ADVANCED,
                now_ms);
        }
    }
}

void audio_session_task(uint32_t now_ms)
{
    audio_storage_process_result_t process_result;

    if (s_state == AUDIO_SESSION_RECORDING)
    {
        if ((uint32_t)(now_ms - s_record_start_ms)
            >= AUDIO_RECORD_MAX_DURATION_MS)
        {
            if (audio_session_stop_recording(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
            return;
        }

        if (audio_full_duplex_capture_read(s_capture_block))
        {
            if (!audio_storage_record_write(&s_storage,
                                            s_capture_block,
                                            AUDIO_CAPTURE_BLOCK_BYTES))
            {
                audio_full_duplex_capture_stop();
                (void)audio_storage_record_stop(&s_storage);
                s_state = AUDIO_SESSION_LIVE;
                audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
            }
        }
    }
    else if (s_state == AUDIO_SESSION_PROCESSING)
    {
        process_result = audio_storage_process_step(&s_storage);

        if (process_result == AUDIO_STORAGE_PROCESS_DONE)
        {
            audio_storage_refresh(&s_storage);
            s_state = AUDIO_SESSION_LIVE;
            audio_status_indicator_set(AUDIO_STATUS_IDLE, now_ms);
        }
        else if (process_result == AUDIO_STORAGE_PROCESS_ERROR)
        {
            s_state = AUDIO_SESSION_LIVE;
            audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        }
    }
    else if (s_state == AUDIO_SESSION_PLAY_RAW
             || s_state == AUDIO_SESSION_PLAY_ADVANCED)
    {
        if (!audio_session_fill_playback_queue(AUDIO_PLAYBACK_QUEUE_DEPTH))
        {
            audio_session_stop_playback(now_ms);
            audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
            return;
        }

        if (s_playback_file_done && audio_full_duplex_playback_empty())
        {
            audio_session_stop_playback(now_ms);
            audio_full_duplex_prompt_request();
        }
    }
}
