/**
 ****************************************************************************************************
 * @file        audio_session.c
 * @brief       将按键事件、实时监听、录音、离线处理和文件播放连接起来。
 *
 * @details
 * 本模块是应用状态机，不直接操作 I2S、DMA 或 SDIO 寄存器：
 *   - LIVE：实时麦克风监听；
 *   - RECORDING：把 RX 数据写入 WAV 临时文件；
 *   - PROCESSING：离线执行降噪和可选变声；
 *   - PLAY_RAW/PLAY_ADVANCED：从前缀队列播放两个版本的录音。
 *
 * FIFO：First-In First-Out，先进先出缓冲区。
 * WAV：Waveform Audio File Format，常见的 PCM 音频文件格式。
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
    AUDIO_SESSION_LIVE = 0,          /* 实时监听，未录音也未播放文件。 */
    AUDIO_SESSION_RECORDING,         /* 正在把 RX FIFO 写入 RAW 临时文件。 */
    AUDIO_SESSION_PROCESSING,        /* 正在离线生成 ADVANCED 文件。 */
    AUDIO_SESSION_PLAY_RAW,          /* 正在播放未处理的 RAW 文件。 */
    AUDIO_SESSION_PLAY_ADVANCED      /* 正在播放经过算法处理的文件。 */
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
    /* 仅在文件播放状态执行停止；切回 LIVE 后恢复实时监听。 */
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

    /*
     * 每次从 WAV 读取 1024 字节并写入播放 FIFO。达到预填块数、队列满
     * 或文件结束时停止。返回 0 表示发生了真实文件错误。
     */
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
    /* 文件不存在时不改变当前状态，也不产生提示音。 */
    if (!audio_storage_exists(&s_storage, file))
    {
        return 0U;
    }

    /* 切换版本时先静默关闭旧播放，随后只对新播放成功操作提示一次。 */
    audio_session_stop_playback(now_ms);

    if (!audio_storage_playback_start(&s_storage, file))
    {
        audio_status_indicator_set(AUDIO_STATUS_ERROR, now_ms);
        return 0U;
    }

    /* 新文件从第一块重新开始，清除上一文件的 EOF（End Of File，文件结束）状态。 */
    s_playback_file_done = 0U;

    /*
     * 参考音乐播放器例程，在切换 TX（Transmit，发送）来源之前预填多个
     * PCM（Pulse Code Modulation，脉冲编码调制）块，避免起播空队列。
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
    /* 录音和离线处理不能并行启动，避免两个状态同时操作同一个文件。 */
    if (s_state == AUDIO_SESSION_RECORDING
        || s_state == AUDIO_SESSION_PROCESSING)
    {
        return 0U;
    }

    /* 先创建文件，再启用采集；文件创建失败时不消耗麦克风数据。 */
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

    /* 先停止新增数据，再把 FIFO 中尚未落盘的块全部写完。 */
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

    /* 修正 WAV 头并关闭文件；随后启动离线降噪和可选变声。 */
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
    /* 上电默认状态：实时监听开启、降噪开启、变声关闭、无文件播放。 */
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
        /* 降噪开关只改变实时监听，不影响已经开始的录音处理。 */
        s_live_denoise_enabled = !s_live_denoise_enabled;
        audio_full_duplex_set_realtime_denoise(s_live_denoise_enabled);
        audio_full_duplex_prompt_request();
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_VOICE_EFFECT_SHORT)
    {
        /* 变声开关在下一个 TX 块边界生效，并锁定到下一次录音。 */
        s_live_voice_effect_enabled = !s_live_voice_effect_enabled;
        audio_full_duplex_set_realtime_voice_effect(
            s_live_voice_effect_enabled);
        audio_full_duplex_prompt_request();
        return;
    }

    if (event == AUDIO_CONTROL_EVENT_LEFT_SHORT)
    {
        /* 左下短按按当前状态执行停止录音、停止播放或切换播放版本。 */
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
        /* 左下长按只在实时监听状态启动新录音。 */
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
        /* 右下短按播放 ADVANCED 版本；再次按下停止。 */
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
        /* 自动停止和手动停止复用同一条收尾路径，防止两套逻辑产生差异。 */
        if ((uint32_t)(now_ms - s_record_start_ms)
            >= AUDIO_RECORD_MAX_DURATION_MS)
        {
            if (audio_session_stop_recording(now_ms))
            {
                audio_full_duplex_prompt_request();
            }
            return;
        }

        /* 每 10 ms 最多写一个 4096 字节块；按音频生产速率计算仍有充足余量。 */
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
        /* 每次任务处理一个 1024 字节块，避免长时间占用按键和文件系统。 */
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
        /*
         * 播放期间持续把文件数据补充到 FIFO。只剩“文件结束且队列为空”
         * 时才真正停止播放并恢复实时监听。
         */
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
