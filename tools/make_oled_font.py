"""从 Fusion Pixel 12px 等宽 BDF 压缩包和 NotoSansSC-VF.ttf 生成固件字模。

用法见 Assets/README.md。平时编译直接使用生成好的文件，不需要安装 Python。
"""

import re
import sys
from pathlib import Path
from zipfile import ZipFile

from PIL import ImageFont


def read_bdf(archive, size):
    # BDF 按行存储，先把每个字转成从左到右的列，最低位对应最上面的点。
    glyphs = {}
    with ZipFile(archive) as z:
        data = z.read(f"fusion-pixel-{size}px-monospaced-zh_hans.bdf").decode()
    ascent = int(re.search(r"FONT_ASCENT (\d+)", data)[1])
    for block in data.split("STARTCHAR ")[1:]:
        lines = block.splitlines()
        char = chr(int(lines[1].split()[1]))
        w, h, left, bottom = map(int, lines[4].split()[1:])
        top = ascent - h - bottom
        pixels = [0] * size
        for y, row in enumerate(lines[6:6+h], top):
            bits = int(row, 16)
            for x in range(w):
                if 0 <= x + left < size and 0 <= y < size and (bits >> (len(row) * 4 - x - 1)) & 1:
                    pixels[x + left] |= 1 << y
        glyphs[char] = pixels
    return glyphs


def fallback(font, char):
    # 原字库缺少少数生僻字和数学符号，以 Noto Sans SC 补齐。
    mask, (left, top) = font.getmask2(char, mode="L", anchor="ls")
    width, height = mask.size
    pixels = [0] * 12
    for y in range(height):
        row = y + top + 10
        for x in range(width):
            column = x + left
            if 0 <= row < 12 and 0 <= column < 12 and mask[y * width + x] >= 110:
                pixels[column] |= 1 << row
    return pixels


def pack(columns):
    # 两列共 24 位，按小端存放。每个汉字 18 字节，半角字符 9 字节。
    return b"".join((a | (b << 12)).to_bytes(3, "little")
                    for a, b in zip(columns[::2], columns[1::2]))


if __name__ == "__main__":
    glyphs = read_bdf(sys.argv[1], 12)
    font = ImageFont.truetype(sys.argv[2], 12)
    font.set_variation_by_axes([400])
    output = Path(__file__).resolve().parents[1] / "Assets" / "font12.bin"
    data = bytearray()
    for code in range(32, 127):
        data.extend(pack(glyphs[chr(code)][:6]))

    # 保留 GB2312 的符号区和汉字区，以 GBK 解码，和 FatFs 的 CP936 一致。
    for high in [*range(0xA1, 0xAA), *range(0xB0, 0xF8)]:
        for low in range(0xA1, 0xFF):
            char = bytes([high, low]).decode("gbk", errors="ignore") or "□"
            pixels = glyphs.get(char) or fallback(font, char)
            data.extend(pack(pixels))
    output.write_bytes(data)
