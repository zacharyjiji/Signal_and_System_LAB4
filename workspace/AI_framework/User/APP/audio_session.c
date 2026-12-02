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

#define AUDIO_SESSION_RECORD_BLOCKS_PER_TASK  3U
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
static uint8_t s_capture_block[AUDIO_STORAGE_BLOCK_BYTES];

static uint8_t audio_session_stop_playback(uint32_t now_ms)
{
    if (s_state == AUDIO_SESSION_PLAY_RAW
        || s_state == AUDIO_SESSION_PLAY_ADVANCED)
    {
        audio_full_duplex_playback_stop();
        audio_storage_playback_stop(&s_storage);
        s_state = AUDIO_SESSION_LIVE;
        s_playback_file_done = 0U;
        audio_status_indicator_set(AUDIO_STATUS_IDLE, now_ms);
        return 1U;
    }

    return 0U;
}

static uint8_t audio_session_start_playback(audio_storage_file_t file,
                                            audio_session_state_t state,
                                            uint32_t now_ms)
{
    if (!audio_storage_exists(&s_storage, file))
    {
        return 0U;
    }

    (void)audio_session_stop_playback(now_ms);

    if (!audio_storage_playback_start(&s_storage, file))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    audio_full_duplex_playback_start();
    s_state = state;
    s_playback_file_done = 0U;
    audio_status_indicator_set(AUDIO_STATUS_IDLE, now_ms);
    return 1U;
}

static uint8_t audio_session_start_recording(uint32_t now_ms)
{
    if (s_state == AUDIO_SESSION_RECORDING
        || s_state == AUDIO_SESSION_PROCESSING)
    {
        return 0U;
    }

    (void)audio_session_stop_playback(now_ms);
    s_recording_voice_effect_enabled = s_live_voice_effect_enabled;

    if (!audio_storage_record_start(&s_storage))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    /*
     * 文件已创建并写好 WAV 占位头后再启动采集，避免 f_open() 的启动延迟占用录音队列。
     */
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
        if (!audio_storage_record_write(&s_storage, s_capture_block))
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
            if (audio_session_stop_playback(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
        else if (s_state == AUDIO_SESSION_PLAY_ADVANCED)
        {
            if (audio_session_start_playback(
                    AUDIO_STORAGE_FILE_RAW,
                    AUDIO_SESSION_PLAY_RAW,
                    now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
        else if (s_state == AUDIO_SESSION_LIVE)
        {
            if (audio_storage_exists(&s_storage, AUDIO_STORAGE_FILE_RAW))
            {
                if (audio_session_start_playback(
                        AUDIO_STORAGE_FILE_RAW,
                        AUDIO_SESSION_PLAY_RAW,
                        now_ms))
                {
                    audio_full_duplex_prompt_request();
                }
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
            if (audio_session_stop_playback(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
        else if (s_state != AUDIO_SESSION_RECORDING
                 && s_state != AUDIO_SESSION_PROCESSING)
        {
            if (audio_session_start_playback(
                    AUDIO_STORAGE_FILE_ADVANCED,
                    AUDIO_SESSION_PLAY_ADVANCED,
                    now_ms))
            {
                audio_full_duplex_prompt_request();
            }
        }
    }
}

void audio_session_task(uint32_t now_ms)
{
    audio_storage_process_result_t process_result;
    audio_storage_play_result_t play_result;
    uint8_t record_blocks;

    if (s_state == AUDIO_SESSION_RECORDING)
    {
        if ((uint32_t)(now_ms - s_record_start_ms)
            >= AUDIO_RECORD_MAX_DURATION_MS)
        {
            (void)audio_session_stop_recording(now_ms);
            return;
        }

        for (record_blocks = 0U;
             record_blocks < AUDIO_SESSION_RECORD_BLOCKS_PER_TASK;
             record_blocks++)
        {
            if (!audio_full_duplex_capture_read(s_capture_block))
            {
                break;
            }

            if (!audio_storage_record_write(&s_storage, s_capture_block))
            {
                audio_full_duplex_capture_stop();
                (void)audio_storage_record_stop(&s_storage);
                s_state = AUDIO_SESSION_LIVE;
                audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
                break;
            }
        }

        /*
         * 录音队列溢出意味着 PCM 时间已经缺失。不要继续生成最终录音文件，
         * 而是关闭当前临时文件并让 DS1 显示错误状态。
         */
        if ((s_state == AUDIO_SESSION_RECORDING)
            && audio_full_duplex_capture_overrun())
        {
            audio_full_duplex_capture_stop();
            (void)audio_storage_record_stop(&s_storage);
            s_state = AUDIO_SESSION_LIVE;
            audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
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
        while (!audio_full_duplex_playback_full() && !s_playback_file_done)
        {
            play_result = audio_storage_playback_read(&s_storage,
                                                      s_capture_block);

            if (play_result == AUDIO_STORAGE_PLAY_BLOCK)
            {
                if (!audio_full_duplex_playback_write(s_capture_block))
                {
                    s_playback_file_done = 1U;
                }
            }
            else if (play_result == AUDIO_STORAGE_PLAY_EOF)
            {
                s_playback_file_done = 1U;
            }
            else
            {
                (void)audio_session_stop_playback(now_ms);
                audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
                return;
            }
        }

        if (s_playback_file_done && audio_full_duplex_playback_empty())
        {
            (void)audio_session_stop_playback(now_ms);
        }
    }
}
