/**
 ****************************************************************************************************
 * @file        audio_storage.h
 * @brief       SD 卡录音、离线处理和 WAV 回放接口。
 ****************************************************************************************************
 */

#ifndef __AUDIO_STORAGE_H
#define __AUDIO_STORAGE_H

#include "./FATFS/source/ff.h"
#include "./APP/audio_offline_pipeline.h"

#define AUDIO_STORAGE_BLOCK_BYTES       1024U

typedef enum
{
    AUDIO_STORAGE_FILE_RAW = 0,
    AUDIO_STORAGE_FILE_ADVANCED
} audio_storage_file_t;

typedef enum
{
    AUDIO_STORAGE_PROCESS_BUSY = 0,
    AUDIO_STORAGE_PROCESS_DONE,
    AUDIO_STORAGE_PROCESS_ERROR
} audio_storage_process_result_t;

typedef enum
{
    AUDIO_STORAGE_PLAY_EOF = 0,
    AUDIO_STORAGE_PLAY_BLOCK,
    AUDIO_STORAGE_PLAY_ERROR
} audio_storage_play_result_t;

typedef enum
{
    AUDIO_STORAGE_PROCESS_ANALYZE = 0, /* 第一遍扫描整段录音并建立噪声模型。 */
    AUDIO_STORAGE_PROCESS_ENHANCE      /* 第二遍生成高级录音。 */
} audio_storage_process_phase_t;

typedef struct
{
    FATFS fs;                         /* 已挂载的 FatFs 卷对象。 */
    FIL record_file;                  /* 原始录音临时文件。 */
    FIL process_input;                /* 离线处理输入 RAW 文件。 */
    FIL process_output;               /* 离线处理输出 ADVANCED 文件。 */
    FIL playback_file;                /* 当前播放文件。 */
    audio_offline_pipeline_t offline_pipeline; /* 离线高级降噪和可选变声状态。 */

    uint8_t process_input_block[AUDIO_STORAGE_BLOCK_BYTES];  /* 离线输入缓存。 */
    uint8_t process_output_block[AUDIO_STORAGE_BLOCK_BYTES]; /* 离线输出缓存。 */
    uint8_t pending_output[AUDIO_STORAGE_BLOCK_BYTES];       /* 待写重叠块。 */
    uint32_t record_data_bytes;       /* 原始 PCM 已写字节数。 */
    uint32_t processed_data_bytes;    /* 处理后 PCM 已写字节数。 */
    uint32_t playback_remaining;      /* 文件剩余 PCM 字节数。 */

    uint8_t sd_ready;                 /* SD 卡挂载成功标志。 */
    uint8_t recording;                /* 原始文件正在写入。 */
    uint8_t processing;                /* 离线处理进行中。 */
    audio_storage_process_phase_t process_phase; /* 当前两遍处理阶段。 */
    uint8_t pending_output_valid;      /* pending_output 含有效块。 */
    uint8_t first_process_output;      /* 丢弃降噪器第一块启动延迟。 */
    uint8_t playback_active;           /* 文件读取流已打开。 */
    uint8_t raw_exists;                /* RAW 正式文件存在。 */
    uint8_t advanced_exists;           /* ADVANCED 正式文件存在。 */
} audio_storage_t;

/** @brief 挂载 SD 卡，清理临时文件并读取正式录音是否存在。 */
uint8_t audio_storage_init(audio_storage_t *storage);

/** @brief 重新检查原始和高级正式文件是否存在。 */
void audio_storage_refresh(audio_storage_t *storage);

/** @brief 返回 SD 卡是否已成功挂载。 */
uint8_t audio_storage_is_ready(audio_storage_t *storage);

/** @brief 判断指定正式录音文件是否存在。 */
uint8_t audio_storage_exists(audio_storage_t *storage,
                             audio_storage_file_t file);

/** @brief 创建原始录音临时 WAV 文件并写入占位头。 */
uint8_t audio_storage_record_start(audio_storage_t *storage);

/** @brief 向原始录音临时文件追加指定字节数的 PCM。 */
uint8_t audio_storage_record_write(audio_storage_t *storage,
                                   const uint8_t *block,
                                   uint32_t block_bytes);

/** @brief 修正 WAV 头并关闭原始录音临时文件。 */
uint8_t audio_storage_record_stop(audio_storage_t *storage);

/** @brief 开始两遍离线处理：高级降噪恒开，小黄人变声由参数指定。 */
uint8_t audio_storage_process_start(audio_storage_t *storage,
                                    uint8_t apply_voice_effect);

/** @brief 每次处理一个音频块；返回继续、完成或错误。 */
audio_storage_process_result_t audio_storage_process_step(
    audio_storage_t *storage);

/** @brief 打开指定正式 WAV 文件准备播放。 */
uint8_t audio_storage_playback_start(audio_storage_t *storage,
                                     audio_storage_file_t file);

/** @brief 读取下一块播放 PCM。 */
audio_storage_play_result_t audio_storage_playback_read(
    audio_storage_t *storage,
    uint8_t *block);

/** @brief 关闭当前播放文件。 */
void audio_storage_playback_stop(audio_storage_t *storage);

#endif
