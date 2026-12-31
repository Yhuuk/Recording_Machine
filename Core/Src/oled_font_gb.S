/* 字模按只读数据链接到 Flash，不占用录音用的 RAM。 */
.section .rodata.oled_font12,"a",%progbits
.global oled_font12
.type oled_font12, %object
oled_font12:
.incbin OLED_FONT_FILE
.size oled_font12, . - oled_font12
/* 95 个半角字符在前，随后是每区 94 个字的中文和符号。 */
.if (. - oled_font12) != (95 * 9 + 81 * 94 * 18)
.error "Invalid 12px font size"
.endif
