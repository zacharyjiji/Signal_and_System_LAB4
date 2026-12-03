# STM32F407 音频项目整体功能、数据通路与函数调用图

## 1. 文档范围

本文梳理 `AI_framework` 在当前 `main` 分支上的实际实现，重点回答三个问题：

1. 固件现在能完成哪些音频功能；
2. PCM 数据怎样在麦克风、DMA、内存队列、DSP、SD 卡和耳机之间流动；
3. 主循环、状态机、文件系统和 DMA 中断分别调用了哪些函数。

本文是静态源码梳理，不修改固件，也不替代实机验证。

## 2. 项目概览

这是一套面向 STM32F407ZGT6、Keil MDK 和 C 语言的无屏幕音频系统。开发板上的麦克风输入与耳机输出可以同时工作；四个黄色按钮负责功能切换、录音和播放。

| 功能 | 当前行为 |
|---|---|
| 上电默认状态 | 实时耳返开启；自适应频谱降噪开启；小黄人变声关闭；不自动录音 |
| 实时监听 | 板载麦克风输入经降噪和可选变声后送到耳机 |
| 录音 | 左下按钮长按开始；保存原始 PCM 到 `AUDIO_RAW.wav`，结束后离线生成 `AUDIO_ADVANCED.wav` |
| 原始录音播放 | 左下按钮短按播放 `AUDIO_RAW.wav`，再次短按停止 |
| 高级录音播放 | 右下按钮短按播放 `AUDIO_ADVANCED.wav`，再次短按停止 |
| 录音时限 | 单次最长 60 秒，到时自动停止并进入离线处理 |
| 高级离线处理 | 第一遍扫描整段录音建立噪声模型，第二遍执行高级降噪；是否执行小黄人变声由“开始录音瞬间”的实时变声状态决定 |
| 提示音 | 成功的降噪/变声切换、录音开始/结束、播放开始/结束时，在 TX 端播放 100 ms、1.5 kHz 提示音 |
| 状态灯 | DS0 每 500 ms 翻转一次；DS1 表示空闲、录音、离线处理或 SD/文件错误 |
| 屏幕功能 | 未使用，也不依赖屏幕 |

当前活动音频算法链是：

```text
实时：自适应频谱降噪 -> 可选小黄人变声
离线：第一遍噪声建模 -> 第二遍高级降噪 -> 可选小黄人变声
```

`audio_voice_filter`（固定滤波）和 `audio_voice_robot`（旧机器人变声）仍在工程中参与编译，但不在当前活动管线中执行。

## 3. 音频格式与输入输出

| 项目 | 当前值 |
|---|---|
| 采样率 | 44.1 kHz |
| PCM 格式 | 16 位有符号整数，`int16_t` |
| 声道 | 双声道 |
| 存储顺序 | 交错排列：`L0, R0, L1, R1, ...` |
| 实时/文件播放块 | 1024 字节；每声道 256 帧 |
| 录音块 | 4096 字节；每声道 1024 帧 |
| 麦克风路径 | 板载 MIC -> ES8388 ADC -> I2S2ext RX DMA |
| 耳机路径 | I2S2 TX DMA -> ES8388 DAC -> `PHONE` 耳机接口 |
| 文件系统 | FatFs，支持 exFAT |
| SD 卡接口 | SDIO |

1024 字节的双声道 16 位 PCM 块对应 256 帧，在 44.1 kHz 下约为 5.8 ms；4096 字节录音块约为 23.2 ms。

## 4. 按键、状态与指示

### 4.1 物理按键映射

| 位置 | GPIO | 操作 | 当前功能 |
|---|---|---|---|
| 上方 | `WK_UP` | 短按 | 切换实时降噪开关 |
| 下方中间 | `KEY1` | 短按 | 切换实时小黄人变声开关 |
| 下方左侧 | `KEY2` | 短按 | 按当前状态停止录音、停止播放或播放原始录音 |
| 下方左侧 | `KEY2` | 长按 800 ms | 仅在实时状态开始新录音 |
| 下方右侧 | `KEY0` | 短按 | 播放高级录音；正在播放时再次短按停止 |

按键采用 10 ms 扫描、2 次采样确认去抖；长按事件在按住达到 800 ms 时只上报一次。

### 4.2 左下按钮的短按分派

| 当前状态 | 左下短按结果 |
|---|---|
| 正在录音 | 停止录音、排空录音 FIFO、修正 WAV 头并启动离线处理 |
| 正在播放原始录音 | 停止播放并恢复实时耳返 |
| 正在播放高级录音 | 切换为播放原始录音 |
| 正在离线处理 | 不操作 |
| 实时监听 | 若 `AUDIO_RAW.wav` 存在则播放；不存在则不操作 |

### 4.3 右下按钮的短按分派

| 当前状态 | 右下短按结果 |
|---|---|
| 正在播放高级录音 | 停止播放并恢复实时耳返 |
| 正在录音或离线处理 | 不操作 |
| 其他状态且有高级录音 | 播放 `AUDIO_ADVANCED.wav` |
| 没有高级录音 | 不操作 |

### 4.4 状态灯

| 灯 | 状态 | 含义 |
|---|---|---|
| DS0 | 每 500 ms 翻转一次 | 主循环心跳 |
| DS1 | 熄灭 | 空闲或文件播放 |
| DS1 | 常亮 | 正在录音 |
| DS1 | 每 120 ms 翻转一次 | 正在离线处理 |
| DS1 | 每 1500 ms 翻转一次 | SD 卡或文件错误，完整周期 3 秒 |

## 5. 数据通路图

```mermaid
flowchart TB
    MIC["板载 MIC"] --> ADC["ES8388 ADC"]
    ADC --> IRX["I2S2ext RX DMA<br/>2 × 4096 B 缓冲"]
    IRX --> RXCB["RX DMA 完成回调"]
    RXCB --> SPLIT["将 4096 B 完成缓冲<br/>拆成 4 × 1024 B"]

    subgraph LIVE["实时监听通路"]
        SPLIT -->|"每个 1024 B 块"| LIVEQ["实时 PCM 队列<br/>8 槽环形缓冲"]
        LIVEQ --> PIPE["audio_pipeline_process()<br/>降噪 → 可选小黄人"]
        PIPE --> SELECT{"TX 来源选择<br/>s_playback_enabled"}
    end

    subgraph RECORD["录音通路"]
        SPLIT -.->|"录音开启时复制完整 4096 B"| CAPQ["录音 FIFO<br/>6 槽 × 4096 B"]
        CAPQ --> RECWRITE["主循环每 10 ms<br/>audio_storage_record_write()"]
        RECWRITE --> FATW["FatFs + SDIO"]
        FATW --> RAWT["AUDIO_RAW_TMP.wav<br/>原始 PCM"]
        STOPREC["停止录音<br/>排空 FIFO + 修正 WAV 头"] -.-> RAWT
    end

    subgraph OFFLINE["停止录音后的离线处理"]
        RAWT --> ANALYZE["第一遍：FatFs 逐块读取<br/>audio_offline_pipeline_analyze()"]
        ANALYZE --> NOISE["逐频点最小值<br/>背景噪声模型"]
        NOISE --> OFFLINE_READ["第二遍：RAW 重新从头读取<br/>1024 B"]
        OFFLINE_READ --> OFFLINE_PIPE["audio_offline_pipeline_process()<br/>高级降噪 → 可选小黄人<br/>变声状态在录音开始时锁定"]
        OFFLINE_PIPE --> ADVWRITE["FatFs 逐块写入"]
        ADVWRITE --> ADVT["AUDIO_ADVANCED_TMP.wav"]
        ADVT --> REPLACE["替换正式文件"]
        RAWT --> REPLACE
        REPLACE --> RAWF["AUDIO_RAW.wav"]
        REPLACE --> ADVF["AUDIO_ADVANCED.wav"]
    end

    subgraph PLAY["文件播放通路"]
        RAWF --> PLAYREAD["FatFs 读取 1024 B 块"]
        ADVF --> PLAYREAD
        PLAYREAD --> PLAYQ["文件播放 FIFO<br/>12 槽环形缓冲"]
        PLAYQ --> PRELOAD["切换 TX 前预填 8 块"]
        PRELOAD --> SELECT
    end

    SELECT -->|"文件播放"| TONE["audio_prompt_tone_process()<br/>TX 端混入提示音"]
    SELECT -->|"实时监听"| TONE
    BUTTON_STATE["成功的按钮状态变化"] -.->|"prompt_request()"| TONE
    TONE --> ITX["I2S2 TX DMA<br/>2 × 1024 B 缓冲"]
    ITX --> DAC["ES8388 DAC"]
    DAC --> PHONE["PHONE 耳机输出"]
```

### 5.1 读图要点

- RX DMA 与 TX DMA 始终属于同一条 I2S 全双工时序链；软件所说的“关闭实时监听”是指 TX 改为读取文件队列，而不是停止 RX DMA。
- 录音开启时，同一份 RX 数据会同时进入实时队列和录音 FIFO，因此录音和耳返可以并行工作。
- 文件播放时，TX 从播放 FIFO 取数据；其他状态下 TX 从实时队列取数据。
- 提示音在 TX 公共出口混入，所以不会写进原始录音，也不会进入离线处理文件。
- 离线高级降噪进行两遍读取：第一遍只建立噪声模型，第二遍才生成高级 PCM。
- 原始录音和高级录音使用临时文件；只有离线处理成功后才替换正式文件，避免中途失败破坏上一版录音。

## 6. 函数调用图

### 6.1 初始化、主循环与业务状态机

```mermaid
flowchart TD
    MAIN["main()"] --> INIT["系统与外设初始化"]
    INIT --> H1["HAL_Init()"]
    INIT --> H2["sys_stm32_clock_init()"]
    INIT --> H3["delay_init()"]
    INIT --> H4["led_init()"]
    INIT --> C1["audio_control_init()"]
    C1 --> C2["key_init()"]
    INIT --> F1["audio_full_duplex_init()"]
    INIT --> S1["audio_session_init()"]

    F1 --> F2["audio_pipeline_init()"]
    F2 --> A1["audio_voice_denoise_init()"]
    F2 --> A2["audio_voice_minion_init()"]
    F1 --> F3["audio_prompt_tone_init()"]
    F1 --> B1["es8388_init() / ES8388 配置"]
    F1 --> B2["i2s_init() / i2sext_init()"]
    F1 --> B3["i2s_samplerate_set()"]
    F1 --> B4["i2s_tx_dma_init() / i2sext_rx_dma_init()"]
    F1 --> B5["i2s_play_start() / i2s_rec_start()"]

    S1 --> S2["audio_full_duplex_set_realtime_denoise()"]
    S1 --> S3["audio_full_duplex_set_realtime_voice_effect()"]
    S1 --> S4["audio_status_indicator_init()"]
    S1 --> S5["audio_storage_init()"]
    S5 --> S6["f_mount()"]

    MAIN --> LOOP["while (1)<br/>约每 10 ms 执行一次"]
    LOOP --> L1["audio_control_scan()"]
    L1 --> L2["audio_control_scan_key()"]
    L2 --> L3["读取 KEY0 / KEY1 / KEY2 / WK_UP"]
    LOOP --> L4["audio_session_handle_event()"]
    LOOP --> L5["audio_session_task()"]
    LOOP --> L6["audio_status_indicator_task()"]
    LOOP --> L7["每 50 次循环翻转 DS0"]

    L4 --> EV1["DENOISE_SHORT<br/>切换实时降噪"]
    EV1 --> E1["audio_full_duplex_set_realtime_denoise()"]
    EV1 --> E2["audio_full_duplex_prompt_request()"]

    L4 --> EV2["VOICE_EFFECT_SHORT<br/>切换实时变声"]
    EV2 --> E3["audio_full_duplex_set_realtime_voice_effect()"]
    EV2 --> E2

    L4 --> EV3["LEFT_LONG<br/>开始录音"]
    EV3 --> E4["audio_session_start_recording()"]
    E4 --> E5["audio_session_stop_playback()"]
    E4 --> E6["audio_storage_record_start()"]
    E4 --> E7["audio_full_duplex_capture_start()"]
    E4 --> E2

    L4 --> EV4["LEFT_SHORT / RIGHT_SHORT<br/>停止、播放或切换文件"]
    EV4 --> E8["audio_session_start_playback()"]
    EV4 --> E9["audio_session_stop_recording()"]
    EV4 --> E10["audio_session_stop_playback()"]
```

### 6.2 录音、离线处理和播放任务

```mermaid
flowchart TD
    TASK["audio_session_task()"] --> STATE{"当前会话状态"}

    STATE -->|"RECORDING"| R1["检查 60 秒时限"]
    R1 -->|"达到时限"| R2["audio_session_stop_recording()"]
    R1 -->|"未达到"| R3["audio_full_duplex_capture_read()"]
    R3 --> R4["audio_storage_record_write()"]

    R2 --> R5["audio_full_duplex_capture_stop()"]
    R5 --> R6["循环 capture_read() 排空 FIFO"]
    R6 --> R7["audio_storage_record_write()"]
    R7 --> R8["audio_storage_record_stop()"]
    R8 --> R9["audio_storage_process_start()"]
    R9 --> R10["audio_offline_pipeline_init()<br/>高级离线算法实例"]
    R9 --> R11["状态改为 PROCESSING"]

    STATE -->|"PROCESSING"| P1["audio_storage_process_step()"]
    P1 --> P2["第一遍：f_read() + analyze()"]
    P2 --> P3["第二遍：f_read()"]
    P3 --> P4["audio_offline_pipeline_process()"]
    P4 --> P5["audio_voice_denoise_advanced_process()"]
    P4 --> P6["audio_voice_minion_process()<br/>录音开始时已决定是否启用"]
    P4 --> P7["f_write()"]
    P7 --> P8["修正 WAV 头并与正式文件交换"]

    STATE -->|"PLAY_RAW / PLAY_ADVANCED"| Y1["audio_session_fill_playback_queue()"]
    Y1 --> Y2["audio_storage_playback_read()"]
    Y2 --> Y3["f_read() 读取 1024 B"]
    Y3 --> Y4["audio_full_duplex_playback_write()"]
    Y1 --> Y5["填满播放 FIFO 或文件结束"]
    Y5 --> Y6["audio_session_stop_playback()"]
    Y6 --> Y7["audio_full_duplex_playback_stop()"]
    Y6 --> Y8["audio_storage_playback_stop()"]
```

### 6.3 DMA 中断热路径

```mermaid
flowchart TD
    RXHW["I2S2ext RX DMA 完成"] --> RXISR["audio_full_duplex_rx_callback()"]
    RXISR --> RX1["识别已完成的 4096 B 缓冲"]
    RX1 --> RX2["拆成 4 个 1024 B 块"]
    RX2 --> RX3["audio_queue_write()"]
    RX1 --> RX4{"s_capture_enabled"}
    RX4 -->|"是"| RX5["audio_capture_queue_write()"]

    TXHW["I2S2 TX DMA 完成"] --> TXISR["audio_full_duplex_tx_callback()"]
    TXISR --> TX1{"s_playback_enabled"}
    TX1 -->|"是"| TX2["audio_playback_queue_read()"]
    TX1 -->|"否"| TX3["在块边界同步降噪/变声开关"]
    TX3 --> TX4["audio_queue_read()"]
    TX4 --> TX5["audio_pipeline_process()"]
    TX5 --> TX6["audio_voice_denoise_process()"]
    TX5 --> TX7["audio_voice_minion_process()"]
    TX2 --> TX8["audio_prompt_tone_process()"]
    TX5 --> TX8
    TX8 --> TX9["写回 TX DMA 缓冲"]
```

### 6.4 DSP 内部调用层次

```mermaid
flowchart TD
    DEN["audio_voice_denoise_process()"] --> DEN1["按声道组装 512 点重叠帧"]
    DEN1 --> DEN2["arm_rfft_fast_f32() 正向 FFT"]
    DEN2 --> DEN3["audio_voice_denoise_spectrum()"]
    DEN3 --> DEN4["自适应噪声功率与平滑增益"]
    DEN4 --> DEN5["arm_rfft_fast_f32() 逆变换"]
    DEN5 --> DEN6["Hann 窗重叠相加并输出 int16 PCM"]

    ADV["audio_voice_denoise_advanced_analyze()"] --> ADV1["逐频点平滑功率与最小值跟踪"]
    ADV1 --> ADV2["冻结离线噪声模型"]
    ADV2 --> ADV3["audio_voice_denoise_advanced_process()"]
    ADV3 --> ADV4["语音存在概率 + 先验 SNR"]
    ADV4 --> ADV5["Wiener 类增益 + 起音/释放平滑"]
    ADV5 --> ADV6["相邻频点 1:2:1 平滑"]
    ADV6 --> ADV7["IFFT + Hann 重叠相加"]

    MIN["audio_voice_minion_process()"] --> MIN1["写入每声道 2048 帧环形缓冲"]
    MIN1 --> MIN2["两个延迟读头 + 线性插值"]
    MIN2 --> MIN3["4/3 变调步长"]
    MIN2 --> MIN4["半颗粒 Hann 交叉淡化"]
    MIN4 --> MIN5["180 Hz 高通"]
    MIN5 --> MIN6["2.5 kHz 峰值提升"]
    MIN6 --> MIN7["8 kHz 低通"]
    MIN7 --> MIN8["限幅并输出 int16 PCM"]
```

## 7. 当前缓冲与时序

| 缓冲或时限 | 深度/大小 | 可覆盖音频时长或作用 |
|---|---:|---|
| I2S RX DMA 单缓冲 | 4096 B | 约 23.2 ms |
| I2S RX DMA 双缓冲合计 | 2 × 4096 B | 约 46.4 ms |
| 实时 PCM 环形队列 | 8 槽 × 1024 B | 最多可用 7 块，约 40.6 ms |
| 录音 FIFO | 6 槽 × 4096 B | 最多可用 5 块，约 116.1 ms |
| 文件播放 FIFO | 12 槽 × 1024 B | 最多可用 11 块，约 63.9 ms |
| 播放预填 | 8 × 1024 B | 切换 TX 来源前先准备约 46.4 ms 文件数据 |
| 主循环调度 | 10 ms | 按键、记录写入、离线步进、状态灯 |
| 按键长按阈值 | 800 ms | 左下按钮开始录音 |
| 录音上限 | 60 s | 触发正常停止和离线处理 |

所有实时队列都采用环形缓冲，并保留一个空槽用于区分“空”和“满”，所以标称 N 槽时最多容纳 N-1 个音频块。

## 8. 模块职责

| 模块 | 职责 |
|---|---|
| `main.c` | 初始化、10 ms 非阻塞调度、DS0 心跳 |
| `audio_control` | GPIO 扫描、去抖、短按/长按事件 |
| `audio_full_duplex` | ES8388/I2S/DMA、实时录音 FIFO、文件播放 FIFO、TX 来源选择 |
| `audio_session` | 实时、录音、离线处理、原始播放、高级播放状态机 |
| `audio_storage` | WAV 头、FatFs、SD 卡、两遍离线读写和正式文件替换 |
| `audio_pipeline` | 实时按“降噪 -> 小黄人”执行并保存实时算法开关 |
| `audio_offline_pipeline` | 离线按“高级降噪 -> 小黄人”执行 |
| `audio_voice_denoise` | 实时 512 点 FFT、自适应噪声估计、维纳增益和重叠相加 |
| `audio_voice_denoise_advanced` | 离线两遍噪声建模、语音存在概率、时频平滑和 Wiener 类增益 |
| `audio_voice_minion` | 双读头变调、交叉淡化和三段滤波 |
| `audio_prompt_tone` | TX 端 100 ms 提示音生成与混音 |
| `audio_status_indicator` | DS1 状态和闪烁节奏 |
| `audio_voice_filter` | 固定滤波实现，当前活动管线未调用 |
| `audio_voice_robot` | 旧机器人变声实现，仅保留用于对照 |

## 9. 关键约束与风险

### 9.1 DSP 运行在 TX DMA 中断中

`audio_pipeline_process()` 当前由 `audio_full_duplex_tx_callback()` 调用。一个 1024 字节块只有约 5.8 ms 的发送周期，降噪 FFT 与变声处理的最坏耗时必须明显小于这个周期，否则会造成周期性断音或咔哒声。

### 9.2 SDIO 读写会阻塞轮询

当前 `sd_read_disk()` 和 `sd_write_disk()` 在阻塞轮询期间关闭全局中断。一次较长的 SD 操作会推迟 I2S RX DMA 回调；即使录音 FIFO 还有空间，发生在 FIFO 之前的 DMA 双缓冲仍可能被覆盖。

### 9.3 录音 FIFO 满时没有独立错误状态

`audio_capture_queue_write()` 在队列满时直接返回，当前稳定版没有向会话层报告“已丢块”。因此实机若出现录音加速或断续，需要同时检查 DMA 覆盖、录音 FIFO 满和 SD 写耗时。

### 9.4 文件播放依赖持续供数

播放开始前预填 8 块，之后主循环继续补充。若 FatFs 读取时间过长导致 TX 队列耗尽，TX 回调会输出静音，表现为短暂停顿；文件必须按 1024 字节整块读取，末尾不足一块会被视为播放错误。

### 9.5 实时与离线状态边界

- 降噪和实时变声开关只改变实时 TX 管线。
- 开始录音时会把当时的实时变声状态复制到 `s_recording_voice_effect_enabled`，离线处理不再跟随之后的按钮变化。
- 录音、离线处理和实时耳返可以同时存在；文件播放期间才由文件 FIFO 接管 TX。

## 10. 源码索引

| 内容 | 文件 |
|---|---|
| 系统入口与 10 ms 调度 | `User/main.c` |
| 按键事件 | `User/APP/audio_control.c` |
| 会话状态与操作顺序 | `User/APP/audio_session.c` |
| I2S/DMA 与音频队列 | `User/APP/audio_full_duplex.c` |
| WAV、FatFs 与离线文件处理 | `User/APP/audio_storage.c` |
| 实时算法编排 | `User/APP/audio_pipeline.c` |
| 自适应降噪 | `User/APP/audio_voice_denoise.c` |
| 离线高级处理编排 | `User/APP/audio_offline_pipeline.c` |
| 离线两遍高级降噪 | `User/APP/audio_voice_denoise_advanced.c` |
| 小黄人变声 | `User/APP/audio_voice_minion.c` |
| TX 提示音 | `User/APP/audio_prompt_tone.c` |
| DS1 状态灯 | `User/APP/audio_status_indicator.c` |

