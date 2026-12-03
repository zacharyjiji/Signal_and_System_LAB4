# 代码阅读说明与术语表

## 1. 实时监听数据通路

```text
板载麦克风
-> ES8388 ADC（模数转换器）
-> I2S RX DMA（双缓冲，4096 字节/缓冲）
-> 实时 PCM 队列
-> 自适应频谱降噪
-> 小黄人变声
-> 提示音混音
-> I2S TX DMA
-> ES8388 DAC（数模转换器）
-> 耳机
```

RX DMA 每完成一个 4096 字节缓冲，会拆成 4 个 1024 字节实时块。录音时另外把一个完整 4096 字节块复制到录音 FIFO。

## 2. 录音数据通路

```text
I2S RX DMA
-> 录音 FIFO（6 个 4096 字节块）
-> 主循环每次写一个 4096 字节块
-> FatFs
-> SDIO
-> SD 卡中的 AUDIO_RAW_TMP.wav
```

停止录音后：

```text
AUDIO_RAW_TMP.wav
-> 第一遍：逐块分析并建立逐频点噪声模型
-> 第二遍：audio_voice_denoise_advanced_process()
   -> 语音存在概率和 Wiener 类增益
-> 可选小黄人变声
-> AUDIO_ADVANCED_TMP.wav
-> 两个临时文件替换正式文件
```

录音达到 60 秒时自动执行相同的停止和离线处理流程。

## 3. 文件播放数据通路

```text
AUDIO_RAW.wav 或 AUDIO_ADVANCED.wav
-> FatFs 读取
-> 文件播放 FIFO
-> I2S TX DMA
-> ES8388 DAC
-> 耳机
```

切换 TX 来源前预填 8 个 1024 字节 PCM 块，避免 DMA 首先读到空队列。

## 4. 按键控制通路

```text
GPIO 电平
-> 去抖
-> 短按/长按事件
-> audio_session 状态机
-> 录音、播放、降噪或变声状态变化
-> 状态灯和可选提示音
```

## 5. 常用英文缩写

| 缩写 | 英文 | 含义 |
|---|---|---|
| ADC | Analog-to-Digital Converter | 模数转换器 |
| DAC | Digital-to-Analog Converter | 数模转换器 |
| I2S | Inter-IC Sound | 数字音频串行总线 |
| IIC/I2C | Inter-Integrated Circuit | 芯片间控制总线 |
| DMA | Direct Memory Access | 外设直接访问存储器 |
| ISR | Interrupt Service Routine | 中断服务函数 |
| PCM | Pulse Code Modulation | 脉冲编码调制，本项目为 16 位有符号采样 |
| FIFO | First-In First-Out | 先进先出缓冲队列 |
| FFT | Fast Fourier Transform | 快速傅里叶变换 |
| IFFT | Inverse Fast Fourier Transform | 逆快速傅里叶变换 |
| SNR | Signal-to-Noise Ratio | 信噪比 |
| HPF | High-Pass Filter | 高通滤波器 |
| LPF | Low-Pass Filter | 低通滤波器 |
| IIR | Infinite Impulse Response | 无限冲激响应滤波器 |
| OLA | Overlap-Add | 重叠相加 |
| PSD | Power Spectral Density | 功率谱密度，本项目用于描述逐频点噪声能量 |
| SPP | Speech Presence Probability | 语音存在概率，用于区分语音和背景噪声 |
| Q15 | Q15 fixed point | 将约 [-1, 1) 映射为 16 位整数 |
| Q16 | Q16 fixed point | 低 16 位保存小数部分 |
| SDIO | Secure Digital Input/Output | SD 卡主机接口 |
| FATFS | Embedded FAT file system | 嵌入式 FAT/exFAT 文件系统库 |
| LBA | Logical Block Address | 逻辑扇区地址 |
| WAV | Waveform Audio File Format | 波形音频文件格式 |

## 6. 模块职责

| 模块 | 主要职责 |
|---|---|
| `main.c` | 初始化和 10 ms 主调度 |
| `audio_control` | 按键去抖、短按和长按识别 |
| `audio_full_duplex` | ES8388、I2S、DMA、音频队列和 TX 来源选择 |
| `audio_pipeline` | 按固定顺序执行降噪和变声 |
| `audio_voice_denoise` | 自适应频谱降噪 |
| `audio_offline_pipeline` | 离线高级降噪和可选变声的顺序编排 |
| `audio_voice_denoise_advanced` | 两遍离线降噪、噪声最低值跟踪、语音存在概率和时频增益平滑 |
| `audio_voice_minion` | 双读头变调和三级滤波 |
| `audio_voice_filter` | 固定语音频带滤波，当前未处于活动链 |
| `audio_voice_robot` | 原机器人变声，仅保留用于对照 |
| `audio_prompt_tone` | TX 端提示音 |
| `audio_storage` | WAV、FatFs、离线处理和文件播放 |
| `audio_session` | 业务状态机和操作顺序 |
| `audio_status_indicator` | DS1 状态灯 |

## 7. 注释规则

- 可以说明“为什么这样做”和“数据从哪里来、到哪里去”。
- 不给明显的赋值或单个自解释变量写重复注释。
- 修改算法时同时更新文件头、README 和 `ARCHITECTURE.md`。
- 第三方 STM32 HAL/CMSIS 源码保持原样，应用边界和板级驱动负责说明业务含义。
