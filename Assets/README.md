# OLED 小字号字库

`font12.bin` 由 95 个 6×12 半角字模和 81×94 个 12×12 全角字模组成。固件编译直接使用该文件，无需联网或安装字体。原来的 8×16 启动和麦克风状态文字仍由 `Core/Inc/OLED_Font.h` 提供。

字模采用 [Fusion Pixel 2026.11.10](https://github.com/TakWolf/fusion-pixel-font/releases/tag/2026.11.10) 的 12 像素等宽简体版。该版缺少的 GB2312 汉字和符号使用 Noto Sans SC 2.04 补齐。字模遵循 SIL OFL 1.1，许可证和版权信息保留在 `FusionPixel/` 和 `OFL.txt` 中。

如需重新生成，在安装了 Pillow 的 Python 环境下，从工程根目录执行以下命令。两个参数分别是原始 BDF 压缩包和可变字体文件的路径。

```powershell
python tools/make_oled_font.py fusion-pixel-font-12px-monospaced-bdf-v2026.11.10.zip C:/Windows/Fonts/NotoSansSC-VF.ttf
```
