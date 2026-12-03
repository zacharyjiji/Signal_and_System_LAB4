# STM32F407 音频项目架构与开发约定

## 1. 文档目的

本文档记录 `AI_framework` 当前代码结构、模块边界、代码风格和扩展规则。后续增加按钮、指示灯、SD 卡录音、回放或其他音频算法时，应继续遵守这些约定，避免功能逐步堆叠到单个文件中。

整体数据通路、函数调用关系、缓冲深度和状态分派图见 `PROJECT_DATA_FLOW_AND_CALL_GRAPH.md`。

当前工程使用 STM32F407ZGT6、Keil MDK、C 语言，音频格式固定为：

- 44.1 kHz
- 16 位有符号 PCM
- 双声道交错存储：`L0, R0, L1, R1, ...`
- 每个 I2S 数据块 1024 字节

## 2. 当前目录职责

| 路径 | 职责 |
|---|---|
| `User/main.c` | 系统入口、基础外设初始化和主循环 |
| `User/APP` | 音频编排和项目专用 DSP 模块 |
| `Drivers/BSP` | 板级硬件驱动，例如 ES8388、I2S、LED、KEY、SDIO |
| `Drivers/SYSTEM` | 时钟、延时等基础系统功能 |
| `Drivers/STM32F4xx_HAL_Driver` | STM32 官方 HAL |
| `Drivers/CMSIS` | Cortex-M4 和器件支持 |
| `Middlewares` | FATFS 等可复用中间件 |
| `Projects/MDK-ARM` | Keil 工程配置 |
| `Output` | 编译和链接生成物，不作为源码维护 |

当前活动编译路径包含 `LED`、`KEY`、`ES8388`、`IIC`、`I2S`、`SDIO`、CMSIS-DSP 和 FatFs。

## 3. 当前运行链路

```text
实时监听：
板载 MIC -> ES8388 ADC -> I2S2ext RX DMA -> 实时队列
-> audio_pipeline -> I2S2 TX DMA -> ES8388 DAC -> PHONE

录音：
I2S RX DMA -> 原始录音队列 -> 主循环 -> FATFS
-> AUDIO_RAW_TMP.wav
-> 第一遍：离线高级降噪分析整段录音，建立噪声模型
-> 第二遍：离线高级降噪 -> 可选小黄人变声
-> AUDIO_ADVANCED_TMP.wav -> 替换两个正式录音

回放：
AUDIO_RAW/ADVANCED.wav -> FATFS -> 文件播放队列
-> I2S TX DMA -> ES8388 DAC -> PHONE
```

文件播放时关闭实时监听，其余状态保持实时监听。固定滤波模块保留但当前不参与处理链。DS0 为程序心跳；DS1 熄灭表示空闲、常亮表示录音、每 120 ms 翻转表示离线处理，错误状态每 1500 ms 翻转一次，完整闪烁周期为 3 秒。

## 4. 当前分层与依赖方向

```text
main
-> audio_control
-> audio_session
   -> audio_storage -> FATFS / SDIO
      -> audio_offline_pipeline
         -> audio_voice_denoise_advanced
         -> audio_voice_minion
   -> audio_status_indicator
   -> audio_full_duplex
      -> audio_pipeline
         -> audio_voice_denoise
         -> audio_voice_minion
      -> BSP: ES8388 / I2S

audio_voice_denoise
-> CMSIS-DSP 实数 FFT

audio_voice_filter
-> 标准 C 整数/浮点运算

audio_voice_minion
-> 标准 C 整数与浮点运算
```

依赖必须保持单向：

- DSP 模块不得包含 BSP、I2S、DMA、按键、LED、FATFS 或屏幕相关代码。
- 硬件 I/O 模块可以调用 DSP 模块。
- DSP 模块之间默认互不依赖，由上层编排调用顺序。
- 按键和 LED 不直接修改 DSP 内部状态，而是在音频块边界提交请求。

## 5. 当前模块接口

### 5.1 语音滤波

```c
void audio_voice_filter_init(audio_voice_filter_t *filter,
                             uint32_t sample_rate,
                             uint8_t channels);

void audio_voice_filter_process(audio_voice_filter_t *filter,
                                const int16_t *input,
                                int16_t *output,
                                uint32_t frame_count);
```

处理内容：

- 80 Hz 二阶高通
- 50 Hz 二阶窄带陷波
- 8 kHz 二阶低通

当前固定滤波调用已注释，保留供后续恢复。

### 5.2 小黄人变声

```c
void audio_voice_minion_init(audio_voice_minion_t *effect,
                             uint32_t sample_rate,
                             uint8_t channels);

void audio_voice_minion_reset(audio_voice_minion_t *effect);

void audio_voice_minion_process(audio_voice_minion_t *effect,
                               const int16_t *input,
                               int16_t *output,
                               uint32_t frame_count,
                               uint8_t channels);
```

处理内容：

- 每个声道 2048 帧环形缓冲
- 两个相差 384 帧的读取头
- 以 4/3 比例和 16.16 定点位置执行线性插值
- 互补 Hann 窗交叉淡化
- 180 Hz 高通、2.5 kHz 峰值提升和 8 kHz 低通

原 `audio_voice_robot.c/h` 保留用于算法对照，但活动管线已注释其调用，不再处理音频。

### 5.3 实时自适应频谱降噪

```c
void audio_voice_denoise_init(audio_voice_denoise_t *denoise,
                              uint8_t channels);

void audio_voice_denoise_process(audio_voice_denoise_t *denoise,
                                 const int16_t *input,
                                 int16_t *output,
                                 uint32_t frame_count);
```

处理内容：

- 512 点实数 FFT
- 256 帧跳步和 50% 重叠
- Hann 窗
- 每频点自适应背景噪声功率
- 平滑维纳增益
- IFFT 与重叠相加

降噪模块依赖 CMSIS-DSP 的 `arm_rfft_fast_f32`，但不依赖硬件 BSP。

### 5.4 离线两遍高级降噪

`audio_voice_denoise_advanced.c/h` 只用于离线文件，不进入实时 DMA 中断。处理分为：

1. `audio_voice_denoise_advanced_analysis_start()`
2. `audio_voice_denoise_advanced_analyze()`：逐块扫描原始录音，建立逐频点噪声最小值模型
3. `audio_voice_denoise_advanced_analysis_finish()`：冻结噪声模型并清除第一遍时间状态
4. `audio_voice_denoise_advanced_process()`：第二遍执行语音存在概率、先验信噪比、时频平滑和重叠相加

高级降噪保持 512 点实数 FFT、256 帧跳步和 50% 重叠，但相对实时算法增加了整段录音先验、语音存在概率、更低的增益下限、起音/释放分段平滑和频点邻域平滑。

`audio_offline_pipeline.c/h` 固定执行“高级降噪 -> 可选小黄人变声”，不访问文件系统。`audio_storage` 负责第一遍和第二遍之间的文件重读。

### 5.5 实时音频管线

`audio_pipeline.c/h` 只负责按“降噪 -> 小黄人变声”的顺序执行，并保存两个算法开关。变声从关闭切到开启时会重置变调历史，避免使用停用期间的旧采样。

`audio_prompt_tone.c/h` 在 TX 统一出口生成并混合 100 ms、1.5 kHz 提示音。提示音不进入 RX 录音或离线处理文件，只在实时降噪/变声切换成功、录音成功开始或结束、文件播放成功开始或完成时请求。60 秒自动停止只有在文件收尾和离线处理成功启动后才提示。

### 5.6 按键与会话

`audio_control.c/h` 每 10 ms 扫描四个按键，产生短按/长按事件。

`audio_session.c/h` 维护实时监听、录音、离线处理、原始播放和高级播放状态，并把按键事件转换为会话操作。单次录音最长 60 秒，达到上限后复用原有停止录音、排空队列、关闭文件和离线处理流程。

### 5.7 SD 存储

`audio_storage.c/h` 负责：

- `AUDIO_RAW.wav`
- `AUDIO_ADVANCED.wav`
- `AUDIO_RAW_TMP.wav`
- `AUDIO_ADVANCED_TMP.wav`
- WAV 头生成和修正
- 分块录制
- 第一遍离线噪声分析
- 第二遍离线高级降噪和可选变声
- 文件播放读取
- SD/FATFS 错误

### 5.8 全双工音频 I/O

`audio_full_duplex_init()` 是当前唯一公共入口，内部负责：

- ES8388 ADC/DAC 配置
- I2S 主从模式配置
- RX/TX DMA 双缓冲
- RX 使用两个 4096 字节 DMA 缓冲，每个回调拆分为 4 个 1024 字节实时 PCM 块
- 录音 FIFO 使用 6 个 4096 字节块，主循环每次写一个完整 FIFO 块到 WAV
- 文件播放队列使用 12 个 1024 字节槽位，切换 TX 来源前预填 8 块
- 软件队列
- 实时队列、录音队列和文件播放队列
- TX 实时监听/文件播放来源选择

## 6. 可扩展性评估

### 6.1 DSP 算法

结论：较好。

现有 DSP 模块符合低耦合高内聚：

- 输入输出边界清楚
- 只处理 PCM 数据块
- 不直接访问硬件
- 状态归模块所有
- 可以单独替换或调整处理顺序

新增滤波、混响、削波、音量、FFT 效果时，应继续采用相同函数模式。

### 6.2 按钮

结论：已建立控制层。

`key.c/key.h` 提供四个按键的 GPIO，`audio_control.c/h` 负责 20 ms 去抖、800 ms 长按和短按事件。当前物理映射为：上方 `WK_UP`、下方左侧 `KEY2`、下方中间 `KEY1`、下方右侧 `KEY0`。

DSP 模块不调用 `key_scan()`。当前事件链为：

```text
key_scan()
-> control_event
-> audio_session / DSP 参数请求
-> 在音频块边界应用
```

这样可以增加短按、长按、组合键和模式切换，而不修改滤波和变声算法。

### 6.3 指示灯

结论：当前 DS1 录音状态灯已由 `audio_status_indicator.c/h` 管理；若要扩展为数个外部指示灯，仍应扩展统一指示层。

当前 `led.h` 用 `LED0`、`LED1` 宏写死两个 GPIO。扩展多个指示灯时应增加统一状态指示层，例如：

```text
indicator_set(INDICATOR_RECORD, ON);
indicator_set(INDICATOR_EFFECT, BLINK_SLOW);
```

状态指示层负责 GPIO 映射和闪烁节奏。音频 ISR 只设置状态事件，不直接运行动画或长时间延时。

### 6.4 SD 卡录音与回放

结论：已按分层方式接入。`audio_session` 管理状态，`audio_storage` 管理 FATFS/WAV，`audio_full_duplex` 管理实时与文件 TX 来源。

当前保持以下边界：

- 不在 DMA ISR 中调用 `f_read()`、`f_write()` 或 `f_sync()`。
- ISR 只负责 PCM 块入队/出队。
- FATFS 操作在 `main` 循环或独立低优先级处理阶段完成。
- 录音写入使用固定深度队列；SD 写入失败会退出录音并点亮错误状态。
- 单次录音达到 60 秒时自动停止并进入离线处理。
- TX 音频来源由明确的实时监听/文件播放标志选择。
- 不能在同一个 TX 回调中无规则地混合麦克风数据与文件数据。

当前职责层：

| 层 | 职责 |
|---|---|
| `audio_full_duplex` | I2S/DMA 收发和固定块队列 |
| `audio_session` | LIVE、RECORD、PLAYBACK 状态和音频源选择 |
| `audio_offline_pipeline` | 第二遍高级降噪和可选小黄人变声的顺序编排 |
| `audio_storage` | WAV 文件、FATFS、SD 卡错误处理 |

当前文件语义：

- `AUDIO_RAW.wav` 保存原始 PCM。
- `AUDIO_ADVANCED.wav` 保存两遍离线高级降噪后的 PCM，并按录音开始时的小黄人开关状态决定是否加入变声。
- 两个最终文件在同一录音会话成功后一起替换。

### 6.5 复位按钮

结论：无需纳入当前软件功能。

开发板复位按钮直接连接 MCU 的 NRST。按下后硬件重启，不需要应用代码处理。若以后需要识别“上电复位/软件复位/看门狗复位”，应增加独立启动诊断模块，不放在音频模块中。

### 6.6 声音输入输出

结论：当前链路稳定，但硬编码程度较高。

当前音频格式、块大小和队列深度位于 `audio_full_duplex.c`。加入 WAV 录音后，格式参数会被存储层同时使用。届时应将采样率、位深、声道数、每帧字节数提取到独立的音频格式定义头文件，避免在录音和播放模块中重复定义。

## 7. 当前主要架构风险

### 风险 1：`audio_full_duplex.c` 的职责边界

该文件仍负责：

- 硬件配置
- DMA 回调
- PCM 队列
- 实时 DSP 管线调用
- 原始录音和文件播放队列
- 输出欠载处理

按钮、文件系统和录音会话已经拆到独立模块。后续若继续增加多路音频源，应再把 DMA I/O 与队列本身拆成独立模块。

### 风险 2：DSP 当前运行在发送 DMA 中断中

当前 DSP 运行在发送 DMA 中断中。频谱降噪每块需要对两个声道执行正反实数 FFT、频点遍历和重叠相加，上线前必须实测最坏中断耗时和音频连续性。

判断原则：

- 最坏 DSP 处理时间必须明显小于一个音频块时间。
- 1024 字节双声道 16 位数据约为 5.8 ms。
- 若处理时间接近块周期，应将 DSP 移出 ISR，由主循环或任务处理。
- 若频谱降噪时出现周期性咔哒或声音断裂，优先减少处理声道数、缩短 FFT 或移出 ISR。

### 风险 2.1：SDIO 关中断时间超过 RX DMA 缓冲窗口

SDIO 阻塞轮询必须在关中断临界区内完成。单个 RX DMA 缓冲可覆盖约 23.2 ms 音频，录音 FIFO 另外提供约 116 ms 的软件缓冲；如果一次 SD 卡写操作连续关中断超过 DMA 窗口，第二个 DMA 缓冲仍可能被覆盖，从而再次造成录音缺块和加速。

排查或修复时应优先缩短 SD 写操作、使用 SD DMA，不能只继续增大软件录音队列，因为 DMA 覆盖发生在软件队列之前。

### 风险 2.2：两遍离线处理延长等待时间

高级降噪需要先扫描全部原始录音，再从文件开头执行第二遍增强。处理仍由主循环每次推进一个 1024 字节块，因此不会一次性长时间阻塞实时监听，但完成时间会明显长于原单遍算法。DS1 的 120 ms 翻转会覆盖整个两遍过程。

### 风险 3：指示灯与按键没有统一控制层

直接在各功能模块中调用按键和 LED 会使功能难以组合，也会让音频回调承担界面职责。按钮事件和指示灯状态应由控制/状态层统一管理。

### 风险 4：公共滤波接口没有参数保护

`audio_voice_filter_init()` 当前假定 `channels <= 2` 且采样率大于 0。当前固定调用不会出错，但作为可复用公共接口，未来增加调用者时需要明确检查或写入前置条件。

## 8. 代码风格约定

### 语言

- 只使用 C 语言，不引入类、命名空间、模板或 C++ 标准库。
- 使用固定宽度整数类型，例如 `uint8_t`、`int16_t`、`uint32_t`。
- 音频采样使用 `int16_t`，不在对外接口中混用字节数组和无类型指针。

### 文件编码

- 项目源文件使用 GBK。
- 换行使用 CRLF。
- 新建 Markdown 文档使用 UTF-8。

### 命名

- 文件名和函数名使用小写下划线风格。
- 模块公共函数带模块前缀，例如 `audio_voice_filter_process()`。
- 类型名使用 `_t` 后缀。
- 宏和常量使用大写。
- 静态内部状态使用 `s_` 前缀。

### 注释

- 每个 `.c/.h` 文件保留 Doxygen 文件头，包括 `@file`、`@brief` 和必要的 `@details`。
- 所有公共函数在头文件中写明 `@brief`、参数和关键前置条件。
- 非直观实现使用行内中文注释说明原因，而不是逐句翻译代码。
- 修改算法时同步更新文件头、README 和本架构文档中的行为描述。
- 数据通路和英文缩写统一参考 `CODE_COMMENT_GUIDE.md`；首次出现的缩写应在邻近注释中写出中文含义。

### 结构与资源

- 不使用动态内存作为实时音频主通路。
- 音频块处理优先原地完成。
- ISR 中只执行有限、可预测的工作。
- 文件系统、按键扫描、LED 动画和复杂状态机放在非 ISR 路径。
- 模块状态由模块自身持有，不暴露全局可变参数。
- 新增功能先选择唯一业务归属，再决定是否创建新模块。

## 9. 添加新功能的固定流程

1. 先判断功能属于 DSP、硬件驱动、控制、存储还是状态编排。
2. 优先新增职责单一的模块，不在现有算法中加入不相关硬件逻辑。
3. DSP 模块提供 `init()` 和 `process()`，输入输出保持 PCM 块接口。
4. 在上层音频编排中只增加一行明确的处理阶段。
5. 按钮和模式变化在音频块边界应用，避免中断与主循环同时写参数。
6. 更新 Keil 工程 Source Group。
7. 更新 README、本文件和 `Program_Progress.md`。
8. 使用 Keil 编译，报告错误、警告和代码/内存大小。
9. 涉及硬件行为时，明确区分“已编译”和“已实机验证”。

## 10. 本次结构审查结论

当前框架：

- 适合继续增加轻量 DSP 阶段
- 适合增加四个按键的基础读取
- 适合在增加控制层后管理多个指示灯
- 不适合直接把 SD 录音和回放塞入 `audio_full_duplex_tx_callback()`

总原则：

> DSP 保持纯函数化，硬件访问集中在 BSP，按钮/指示灯/文件系统集中到各自服务层，状态切换由上层音频会话统一编排。

## 11. 审查范围

- 已逐文件审查：`User/APP` 全部项目模块、`main.c`、Keil 工程引用、README 和相关 BSP 接口。
- 已检查但未逐行审查：STM32 HAL、CMSIS、FatFs 官方实现。
- 生成目录 `Output` 不作为源码审查对象。
- 当前工程最近一次 Keil 编译结果为 0 errors、0 warnings；Code=50984，RO-data=296080，RW-data=72，ZI-data=126128。
