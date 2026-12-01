# STM32F407 音频项目架构与开发约定

## 1. 文档目的

本文档记录 `AI_framework` 当前代码结构、模块边界、代码风格和扩展规则。后续增加按钮、指示灯、SD 卡录音、回放或其他音频算法时，应继续遵守这些约定，避免功能逐步堆叠到单个文件中。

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

目前参与编译的板级驱动只有 `LED`、`ES8388`、`IIC`、`I2S`。`KEY`、`SDIO`、`FATFS` 等源码已经存在，但尚不在活动编译路径中。

## 3. 当前运行链路

```text
板载 MIC
-> ES8388 ADC
-> I2S2ext RX DMA
-> 三块软件队列
-> audio_voice_denoise
-> I2S2 TX DMA
-> ES8388 DAC
-> PHONE 耳机输出
```

当前测试版本只启用自适应频谱降噪。固定滤波和机器人变声模块仍保留并参与编译，但处理调用已注释。键盘、SD 卡和屏幕不参与当前运行链路。DS0 红色 LED 每 500 ms 翻转一次，作为主循环心跳。

## 4. 当前分层与依赖方向

```text
main
-> audio_full_duplex
   -> audio_voice_denoise
   -> BSP: ES8388 / I2S / LED

audio_voice_denoise
-> CMSIS-DSP 实数 FFT

audio_voice_filter
-> 标准 C 整数/浮点运算

audio_voice_robot
-> 标准 C 整数运算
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

### 5.2 机器人变声

```c
void audio_voice_robot_init(audio_voice_robot_t *effect,
                            uint32_t sample_rate);

void audio_voice_robot_process(audio_voice_robot_t *effect,
                               const int16_t *input,
                               int16_t *output,
                               uint32_t frame_count,
                               uint8_t channels);
```

处理内容为 30 Hz 环形调制，使用 64 点 Q15 正弦表和连续整数相位。

当前机器人处理调用已注释，保留供后续恢复。

### 5.3 自适应频谱降噪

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

### 5.4 全双工音频编排

`audio_full_duplex_init()` 是当前唯一公共入口，内部负责：

- ES8388 ADC/DAC 配置
- I2S 主从模式配置
- RX/TX DMA 双缓冲
- 软件队列
- 当前启用的 DSP 处理调用顺序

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

结论：可扩展，但应先建立控制层。

现有 `key.c/key.h` 已支持 `KEY0`、`KEY1`、`KEY2`、`WK_UP` 四个按键。当前未编译进工程。

后续不应在 DSP 模块中调用 `key_scan()`。推荐增加独立控制模块：

```text
key_scan()
-> control_event
-> audio_session / DSP 参数请求
-> 在音频块边界应用
```

这样可以增加短按、长按、组合键和模式切换，而不修改滤波和变声算法。

### 6.3 指示灯

结论：当前仅适合两个板载 LED，不能直接支持“数个指示灯”而不扩展。

当前 `led.h` 用 `LED0`、`LED1` 宏写死两个 GPIO。扩展多个指示灯时应增加统一状态指示层，例如：

```text
indicator_set(INDICATOR_RECORD, ON);
indicator_set(INDICATOR_EFFECT, BLINK_SLOW);
```

状态指示层负责 GPIO 映射和闪烁节奏。音频 ISR 只设置状态事件，不直接运行动画或长时间延时。

### 6.4 SD 卡录音与回放

结论：驱动和 FATFS 资源已具备，但当前音频框架还缺少“音频源/目的地管理”，不能直接塞入现有 TX 回调。

现有资源：

- `Drivers/BSP/SDIO`
- `Middlewares/FATFS`
- 参考实验中的 WAV 录音和播放代码

加入 SD 卡前必须保持以下边界：

- 不在 DMA ISR 中调用 `f_read()`、`f_write()` 或 `f_sync()`。
- ISR 只负责 PCM 块入队/出队。
- FATFS 操作在 `main` 循环或独立低优先级处理阶段完成。
- 录音写入使用缓冲队列，并检查队列满、SD 写入失败和播放欠载。
- TX 音频来源必须由明确状态机管理，例如 `LIVE`、`RECORD`、`PLAYBACK`。
- 不能在同一个 TX 回调中无规则地混合麦克风数据与文件数据。

建议在真正加入 SD 卡时引入三个职责层：

| 层 | 职责 |
|---|---|
| `audio_io` | I2S/DMA 收发和固定块队列 |
| `audio_session` | LIVE、RECORD、PLAYBACK 状态和音频源选择 |
| `audio_storage` | WAV 文件、FATFS、SD 卡错误处理 |

录音还必须明确保存的是“原始输入”还是“滤波/变声后的输出”，不能把两种语义混在一个文件中。

### 6.5 复位按钮

结论：无需纳入当前软件功能。

开发板复位按钮直接连接 MCU 的 NRST。按下后硬件重启，不需要应用代码处理。若以后需要识别“上电复位/软件复位/看门狗复位”，应增加独立启动诊断模块，不放在音频模块中。

### 6.6 声音输入输出

结论：当前链路稳定，但硬编码程度较高。

当前音频格式、块大小和队列深度位于 `audio_full_duplex.c`。加入 WAV 录音后，格式参数会被存储层同时使用。届时应将采样率、位深、声道数、每帧字节数提取到独立的音频格式定义头文件，避免在录音和播放模块中重复定义。

## 7. 当前主要架构风险

### 风险 1：`audio_full_duplex.c` 可能演变为中心化“大杂烩”

它目前同时负责：

- 硬件配置
- DMA 回调
- PCM 队列
- DSP 调度
- 输出欠载处理

继续加入 SD 播放、录音、按钮状态后，该文件会快速失去内聚性。

触发重构的条件：

- 出现第二个音频源或第二个音频目的地
- 需要同时录音和播放
- 文件播放与实时麦克风播放需要切换

触发后应将 DMA I/O、音频会话和 DSP 编排拆分。

### 风险 2：DSP 当前运行在发送 DMA 中断中

当前 DSP 运行在发送 DMA 中断中。频谱降噪每块需要对两个声道执行正反实数 FFT、频点遍历和重叠相加，上线前必须实测最坏中断耗时和音频连续性。

判断原则：

- 最坏 DSP 处理时间必须明显小于一个音频块时间。
- 1024 字节双声道 16 位数据约为 5.8 ms。
- 若处理时间接近块周期，应将 DSP 移出 ISR，由主循环或任务处理。
- 若频谱降噪时出现周期性咔哒或声音断裂，优先减少处理声道数、缩短 FFT 或移出 ISR。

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
- 当前工程最近一次 Keil 编译结果为 0 errors、0 warnings；Code=18600，RO-data=120512，RW-data=40，ZI-data=25232。
