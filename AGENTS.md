# recording_pen 工程指南

本工程使用 STM32F411CEU6、STM32CubeMX、STM32F4 HAL 和 C11。默认用中文沟通，代码沿用所在文件的命名和缩进风格。

## 修改工程

- 修改引脚、时钟、触发源或中断前，核对 `recording_pen.ioc`、`Core/Inc/main.h` 和对应的外设初始化代码。硬件配置优先通过 CubeMX 调整，重新生成后检查差异，避免覆盖用户逻辑。
- 在 CubeMX 生成的文件中，将手写逻辑放在对应的 `USER CODE BEGIN` 和 `USER CODE END` 之间。独立模块放在 `Core/Src` 和 `Core/Inc`，新增源文件时更新根目录 `CMakeLists.txt` 的 `target_sources`。
- 优先在应用层或适配层实现功能，避免直接修改 `Drivers/` 和 `Middlewares/` 下的第三方源码。

## 代码注释

- 所有手写代码的注释统一用通俗易懂的中文，函数名、参数名和宏名保留原文。新增或修改逻辑时同步补充或更新相关注释，保留 CubeMX 自动生成的标记和第三方库原注释。
- 在关键步骤旁用一两句话说明用途、这样做的原因或容易出错的地方。避免逐行复述代码或堆砌大段注释。SPI 初始化、TIM 时钟等常规配置可省略注释，涉及特殊时序或采样率计算时说明取值依据。
- **重点注释 FatFs。** 在封装函数或首次调用处，简要说明函数何时使用、关键参数的含义和单位、哪些参数会带回结果，以及如何判断操作成功。相同用法只解释一次，后续只说明差异。
- 例如，使用 `f_open` 时说明所选模式对已有文件的影响。在 `user_diskio.c` 中说明 `sector` 是起始扇区号，`count` 是扇区数量。

写入录音数据时，可用一条短注释说明为什么要核对字节数。

```c
/* 计划写入 len 字节。即使返回 FR_OK，也要核对实际写入的字节数 written 是否等于 len。 */
FRESULT result = f_write(&file, buffer, len, &written);
```

## 录音与存储

- 采集入口在 `Core/Src/microphone_input.c`，采样参数在 `Core/Inc/microphone_input.h`。当前由 TIM2 更新事件通过 TRGO 触发 ADC1 采集 PA1，DMA2 Stream0 以循环模式传输。启动时先准备 ADC 和 DMA，再启动 TIM2。
- 修改采样率时，按 `TIM2 时钟 / ((PSC + 1) × (ARR + 1))` 核算实际频率，并与头文件中的采样率保持一致。当前 TIM2 时钟为 100 MHz，采样率为 16 kHz。
- 当前录音 2 秒，共 32,000 个 `uint16_t` 样本，录音数组占 64,000 字节，另有 DMA 缓冲区。调整时长或分块时，检查总样本数能否被 `DMA_BLOCK_SAMPLES` 整除，并根据 `STM32F411xx_FLASH.ld` 核对 128 KiB RAM 的余量。
- DMA 半传输和全传输回调只处理已完成的数据块。将可能等待 HAL 时基的 `HAL_ADC_Stop_DMA` 保留在主循环的 `MicrophoneInput_Poll()` 中。OLED 刷新和文件读写也放在中断外。
- 实现录音保存前，核对 `FATFS/Target/ffconf.h` 的 `_FS_READONLY` 和 `FATFS/Target/user_diskio.c`。当前 FatFs 配置为只读，底层扇区读写仍是占位实现，返回 `RES_OK` 不代表已完成实际传输。

## 构建与验证

修改固件或构建配置后，在工程根目录使用 CMake、Ninja 和 Arm GNU 工具链验证构建。

```powershell
cmake --preset Debug
cmake --build --preset Debug
```

- 需要验证发布构建时，将两条命令中的 `Debug` 换成 `Release`。检查编译警告和链接器报告的 RAM、Flash 占用。需要定位内存开销时查看对应构建目录的 `recording_pen.map`。
- 修改采集流程后，上板时检查 OLED 能否从 `MIC: RECORDING` 进入 `MIC: DONE`，核对样本数，并比较安静与有声环境下的峰峰值。交付时分别说明编译和上板验证结果，注明未验证的项目。
