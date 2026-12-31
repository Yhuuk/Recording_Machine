# MP3 解码接入说明

工程使用 [minimp3 单头文件版本](https://github.com/lieff/minimp3/tree/928adbca79502dbeb4cd6dc8194c31c36228e221)，上游的 `minimp3.h` 和 CC0 许可文件原样保存在 `Middlewares/Third_Party/minimp3`。CMake 对 `mp3_decoder.c` 和 `audio_player.c` 单独启用 `-O2`。仅在解码模块中定义一次 `MINIMP3_IMPLEMENTATION`，启用 Layer III 和标量运算。

## 文件和 PCM 的生命周期

1. 在主循环中用 `FileBrowser_OpenSelected` 只读打开文件，检查返回值是否为 `FR_OK`。解码期间不能用同一文件对象试读其他歌曲。
2. `MP3Decoder_Begin` 借用文件并申请共享区。申请失败或文件定位失败时由调用者关闭文件。
3. 每次调用 `MP3Decoder_Next` 得到一帧或结束状态。`MP3_FRAME_READY` 表示有 PCM 数据，字节数为每声道样本数 × 声道数 × 2。下次调用前要消费或复制这帧数据。
4. 结束或出错时调用 `MP3Decoder_End` 归还内存，再用 `f_close` 关闭文件。只有详情页的静音验证限制为 8 帧。

## 从解码到扬声器

- `music_browser.c` 打开选中的文件，调用 `AudioPlayer_Start`，在主循环中持续调用 `AudioPlayer_Poll`。播放器内部负责解码器的申请和释放。返回完成或错误后，浏览器关闭文件并恢复列表。
- `audio_player.c` 在主循环中每次最多解码一个有效帧。双声道取左右平均，单声道直接复制。12 个队列槽占 27,648 字节，留一个空槽区分满和空。预先准备 11 帧后启动 DMA，短文件提前到结尾也能播放。48 kHz 下可缓冲约 264 ms。
- `audio_output.c` 统一管理试音与音乐的 I2S2 输出。使用 52.2 MHz PLLI2S，16 位双声道，无 MCLK。实际采样率等于 52.2 MHz 除以 32 再除以最接近的整数分频值。44.1 kHz 和 48 kHz 文件分别约为 44,088 Hz 和 47,978 Hz。试音会重新设置为 16 kHz。
- DMA1 Stream4 每发送 192 对左右样本触发一次半区回调。回调从已发布的队列槽取数据，平滑调节音量后复制到空闲半区的左右声道。回调不访问 TF、不解码、不刷新屏幕。长按停止、自然结束或出错时，主循环在停止 DMA 后归还共享区。

## RAM 分配

录音和解码互斥。开机录音完成并统计峰峰值后，`MicrophoneInput_ReleaseSamples` 归还 64,000 字节的共享区。解码器使用其中的 16 KiB 压缩输入缓冲、最多 4,608 字节的 PCM 和解码状态。ADC 循环 DMA 缓冲保持独立。以后要保存录音，必须先完成写入再归还共享区。

帧解码的临时数组在栈上。当前 Arm GCC 的 `.su` 文件估算 `mp3dec_decode_frame` 自身占 16,592 字节，尚未计入上层调用和中断。链接脚本与 CubeMX 均预留 32 KiB 栈。更换库或编译选项后应重新核对栈用量和链接报告。
