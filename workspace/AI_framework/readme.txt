/**
 ****************************************************************************************************
 * 实验说明
 * 名称：麦克风采集、自适应频谱降噪与耳机播放实验
 * 平台：正点原子探索者 STM32F407 开发板
 *
 * 音频通路
 *   Microphone -> ES8388 ADC -> I2S2ext RX DMA
 *              -> software queue
 *              -> 自适应频谱降噪
 *              -> I2S2 TX DMA -> ES8388 DAC -> headphone
 *
 * 配置
 *   采样率     ：44100 Hz
 *   采样位数   ：16 位
 *   声道数     ：2
 *   DMA 数据块 ：每个方向 1024 字节
 *   队列深度   ：3 个数据块
 *
 * 运行行为
 *   1. 采集和播放同时启动并持续运行。
 *   2. 当前测试版本只启用自适应频谱降噪，固定滤波和机器人变声调用已注释。
 *   3. 如果没有可用的采集数据，播放 DMA 将收到静音数据。
 *   4. 不使用屏幕、SD 卡访问或 WAV 录音。
 *
 * 硬件说明
 *   1. 建议使用耳机测试；扬声器默认静音，以避免声反馈。
 *   2. 如需通过扬声器监听，可以调高 User/APP/audio_full_duplex.c 中的
 *      AUDIO_SPEAKER_VOLUME，但容易产生啸叫。
 *   3. 程序要求开发板麦克风输入和 ES8388 音频编解码器工作正常。
 *   4. 自适应频谱降噪使用 512 点实数 FFT、256 帧跳步、Hann 窗和重叠相加。
 *   5. 降噪模块持续更新背景噪声功率，并使用平滑频域增益抑制稳定环境噪声。
 *   6. 复位后先保持环境安静约 1 秒，使噪声估计初步稳定，再开始说话。
 *
 * 自适应频谱降噪接口
 *   audio_voice_denoise_init(denoise, channels)
 *     初始化 FFT、Hann 窗、重叠缓冲和噪声估计状态。
 *   audio_voice_denoise_process(denoise, input, output, frame_count)
 *     每次处理 256 帧交错 16 位 PCM。
 *
 * 固定滤波接口（当前注释，保留供后续恢复）
 *   audio_voice_filter_init(filter, sample_rate, channels)
 *     根据采样率和声道数初始化三级滤波器。
 *   audio_voice_filter_process(filter, input, output, frame_count)
 *     原地处理交错的 16 位 PCM。
 *
 * 机器人变声接口
 *   audio_voice_robot_init(effect, sample_rate)
 *     初始化效果状态，并根据采样率计算调制波相位步长。
 *   audio_voice_robot_process(effect, input, output, frame_count, channels)
 *     处理交错的 16 位 PCM；支持输入输出使用同一缓冲区。
 *
 * 当前开关状态
 *   自适应频谱降噪：启用
 *   固定语音滤波：已注释
 *   机器人变声：已注释
 ****************************************************************************************************
 */
