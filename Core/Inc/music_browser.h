#ifndef MUSIC_BROWSER_H
#define MUSIC_BROWSER_H

/* 在卡识别成功、麦克风采集结束后启动一次。目录和 OLED 只能在主循环操作。 */
void MusicBrowser_Start(void);
void MusicBrowser_Poll(void);

#endif /* MUSIC_BROWSER_H */
