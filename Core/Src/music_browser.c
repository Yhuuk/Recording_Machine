#include "music_browser.h"

#include "audio_test.h"
#include "audio_player.h"
#include "buttons.h"
#include "fatfs.h"
#include "file_browser.h"
#include "mp3_decoder.h"
#include "oled.h"
#include "tf_card.h"

#include <stdio.h>
#include <string.h>

#define MIC_RESULT_MS 3000U
#define TITLE_ROWS OLED_BODY_ROWS
#define TITLE_COLUMNS 20U
#define PROBE_FRAMES 8U

static uint32_t started_at;
static FRESULT read_result;
static enum { STOPPED, WAIT_MIC_RESULT, BROWSING, DETAILS, PLAYING, DECODING, DECODE_RESULT,
              ERROR_SCREEN, NO_CARD } state;
static bool testing;
static FRESULT directory_error;

static struct
{
  MP3Frame last;
  uint32_t max_ms;
  uint16_t frames;
  uint16_t peak;
} probe;

/* 详情页按实际换行位置保存偏移。即使每行最后都空出一个半角位置也有足够空间。 */
static size_t detail_offsets[_MAX_LFN / (TITLE_COLUMNS * TITLE_ROWS) + 2U];
static uint8_t detail_page;
static bool more_details;

static const FileEntry *Selected(void)
{
  return FileBrowser_Item(FileBrowser_List()->current);
}

static const char *CardName(void)
{
  const TF_CardType type = TF_Card_GetInfo()->type;
  return type == TF_CARD_SDHC ? "SDHC" : type == TF_CARD_SDXC ? "SDXC" : "SDSC";
}

/* GBK 汉字占两个半角位置，箭头右侧可排 20 个半角字符，目录图标再占两个。 */
static uint8_t SplitTitle(const FileEntry *item, char rows[][TITLE_COLUMNS + 1U], uint8_t limit)
{
  const char *name = item->name;
  size_t left = strlen(name);
  if (!item->folder && left > 4U)
  {
    left -= 4U;  /* 只隐藏显示时的 .mp3，试读时仍使用完整路径。 */
  }

  const size_t columns = item->folder ? TITLE_COLUMNS - 2U : TITLE_COLUMNS;
  uint8_t count = 0U;
  while (left != 0U && count < limit)
  {
    char *row = rows[count++];
    const bool shorten = count == limit && left > columns;
    const size_t width = shorten ? columns - 3U : columns;
    size_t used = 0U;
    while (used < left)
    {
      const size_t bytes = (uint8_t)name[used] >= 0x81U && used + 1U < left ? 2U : 1U;
      if (used + bytes > width)
      {
        break;  /* 行末只有一个半角位置时，把汉字整体移到下一行。 */
      }
      used += bytes;
    }
    memcpy(row, name, used);
    strcpy(row + used, shorten ? "..." : "");
    name += used;
    left -= used;
  }
  return count;
}

static void DrawTitles(void)
{
  const FileList *list = FileBrowser_List();
  if (list->total == 0U)
  {
    OLED_DrawCompactLine(3U, 0U, "EMPTY FOLDER");
    if (list->depth != 0U)
    {
      OLED_DrawCompactLine(5U, 0U, "HOLD OK TO RETURN");
    }
    return;
  }

  /* 每四项一页，选中项可占多行。回到父目录时由原序号还原页码和光标行。 */
  uint32_t first = list->current - (list->current - 1U) % TITLE_ROWS;
  const uint32_t last = first + TITLE_ROWS - 1U;
  char rows[TITLE_ROWS][TITLE_COLUMNS + 1U];
  const uint8_t lines = SplitTitle(Selected(), rows, TITLE_ROWS);
  if (list->current - first + lines > TITLE_ROWS)
  {
    first = list->current - (TITLE_ROWS - lines);
  }

  uint8_t line = OLED_BODY_FIRST_LINE;
  const uint8_t end = OLED_BODY_FIRST_LINE + TITLE_ROWS;
  for (uint32_t n = first; n <= last && n <= list->total && line < end; ++n)
  {
    const FileEntry *item = FileBrowser_Item(n);
    const uint8_t x = item->folder ? 18U : 6U;
    OLED_DrawCompactLine(line, 0U, n == list->current ? ">" : "-");
    if (item->folder)
    {
      OLED_DrawFolder(line, 6U);
    }
    if (n == list->current)
    {
      for (uint8_t i = 0U; i < lines; ++i)
      {
        OLED_DrawCompactLine(line++, x, rows[i]);
      }
    }
    else
    {
      char preview[1][TITLE_COLUMNS + 1U];
      SplitTitle(item, preview, 1U);
      OLED_DrawCompactLine(line++, x, preview[0]);
    }
  }
}

static void ShowList(const char *notice)
{
  const FileList *list = FileBrowser_List();
  const FileEntry *item = Selected();
  char top[32];
  char bottom[32];
  /* 顶部显示当前目录，移动到文件夹时仅改变类型提示，不提前显示子目录内容。 */
  const char *label = list->depth == 0U ? " ROOT" : strrchr(list->path, '/');
  snprintf(top, sizeof(top), "%lu/%lu", (unsigned long)list->current, (unsigned long)list->total);
  if (strlen(top) <= 6U)
  {
    char counts[sizeof(top)];
    strcpy(counts, top);
    snprintf(top, sizeof(top), "%s %.6s", CardName(), counts);
  }
  if (notice != NULL)
  {
    snprintf(bottom, sizeof(bottom), "%s", notice);
  }
  else if (item == NULL || item->folder)
  {
    strcpy(bottom, item == NULL ? "EMPTY" : "FOLDER");
  }
  else if (read_result != FR_OK)
  {
    snprintf(bottom, sizeof(bottom), "READ ERR %u", (unsigned)read_result);
  }
  else if (item->size < 1024U)
  {
    snprintf(bottom, sizeof(bottom), "MP3 %luB", (unsigned long)item->size);
  }
  else if (item->size < 10000U * 1024U)
  {
    snprintf(bottom, sizeof(bottom), "MP3 %luKiB", (unsigned long)(item->size / 1024U));
  }
  else
  {
    snprintf(bottom, sizeof(bottom), "MP3 %luMiB", (unsigned long)(item->size / (1024U * 1024U)));
  }
  OLED_BeginFrame();
  OLED_DrawHeader(label, top, bottom);
  DrawTitles();
  OLED_EndFrame();
}

static void ShowDetails(void)
{
  const FileEntry *item = Selected();
  const char *text = item->name + detail_offsets[detail_page];
  OLED_BeginFrame();
  for (uint8_t i = 0U; i < TITLE_ROWS; ++i)
  {
    text = OLED_DrawCompactLine(OLED_BODY_FIRST_LINE + i, 0U, text);
  }
  more_details = *text != '\0';
  if (more_details)
  {
    detail_offsets[detail_page + 1U] = (size_t)(text - item->name);
  }
  char top[24];
  char bottom[24];
  snprintf(top, sizeof(top), "NAME %u%s", (unsigned)detail_page + 1U, more_details ? " +" : "");
  snprintf(bottom, sizeof(bottom), "%luB", (unsigned long)item->size);
  OLED_DrawHeader(" MP3 INFO", top, bottom);
  OLED_EndFrame();
}

static void ShowError(FRESULT result)
{
  directory_error = result;
  state = ERROR_SCREEN;
  OLED_Clear();
  OLED_ShowString(1U, 1U, "FATFS ERROR");
  OLED_ShowNum(1U, 13U, (uint32_t)result, 2U);
  if (result == FR_NO_FILESYSTEM)
  {
    OLED_ShowString(2U, 1U, "NO FAT VOLUME");
  }
  else if (result == FR_DISK_ERR)
  {
    OLED_ShowString(2U, 1U, "CMD17 READ ERR");
  }
  OLED_ShowString(4U, 1U, "OK: RETRY ROOT");
}

static void RefreshList(FRESULT result)
{
  if (result != FR_OK)
  {
    ShowError(result);
    return;
  }
  state = BROWSING;
  const FileEntry *item = Selected();
  /* 文件夹与空目录都不试读，只有选中 MP3 时才打开它。 */
  read_result = item != NULL && !item->folder ? FileBrowser_ReadHead() : FR_OK;
  ShowList(NULL);
}

static void HandleDetails(Button key)
{
  if (key == BUTTON_CONFIRM_LONG || (key == BUTTON_CONFIRM && !more_details))
  {
    state = BROWSING;
    ShowList(NULL);
  }
  else if (key == BUTTON_UP && detail_page > 0U)
  {
    --detail_page;
    ShowDetails();
  }
  else if ((key == BUTTON_DOWN || key == BUTTON_CONFIRM) && more_details)
  {
    ++detail_page;
    ShowDetails();
  }
}

static void HandleList(Button key)
{
  const FileList *list = FileBrowser_List();
  const FileEntry *item = Selected();
  if (key == BUTTON_CONFIRM_LONG)
  {
    /* 返回操作也适用于没有任何可显示项目的目录。根目录保持原位置。 */
    if (list->depth > 0U)
    {
      RefreshList(FileBrowser_Back());
    }
  }
  else if ((key == BUTTON_UP || key == BUTTON_DOWN) && list->total > 1U)
  {
    RefreshList(FileBrowser_Move(key == BUTTON_DOWN));
  }
  else if (key == BUTTON_CONFIRM && item != NULL)
  {
    if (item->folder)
    {
      if (list->depth == FILE_BROWSER_MAX_DEPTH)
      {
        ShowList("DEPTH LIMIT");
        return;
      }
      RefreshList(FileBrowser_Enter());
    }
    else
    {
      state = DETAILS;
      detail_page = 0U;
      detail_offsets[0] = 0U;
      ShowDetails();
    }
  }
}

static void ShowDecodeResult(FRESULT result)
{
  char line[40];
  state = DECODE_RESULT;
  OLED_BeginFrame();
  if (result != FR_OK || probe.frames == 0U)
  {
    OLED_DrawHeader(" MP3", "DECODE ERR", "");
    if (result == FR_OK)
    {
      strcpy(line, "NO VALID MP3 FRAME");
    }
    else
    {
      snprintf(line, sizeof(line), "FATFS ERR %u", (unsigned)result);
    }
    OLED_DrawCompactLine(3U, 0U, line);
    OLED_DrawCompactLine(6U, 0U, "OK TO RETURN");
  }
  else
  {
    const MP3Frame *last = &probe.last;
    OLED_DrawHeader(" MP3", "DECODE OK", last->channels == 2U ? "STEREO" : "MONO");
    snprintf(line, sizeof(line), "%lu Hz  %u kbps", (unsigned long)last->sample_rate_hz,
             (unsigned)last->bitrate_kbps);
    OLED_DrawCompactLine(3U, 0U, line);
    snprintf(line, sizeof(line), "%u/ch  PCM %uB", (unsigned)last->samples_per_channel,
             (unsigned)(last->samples_per_channel * last->channels * sizeof(int16_t)));
    OLED_DrawCompactLine(4U, 0U, line);
    snprintf(line, sizeof(line), "%u frames  MAX %lums", (unsigned)probe.frames,
             (unsigned long)probe.max_ms);
    OLED_DrawCompactLine(5U, 0U, line);
    snprintf(line, sizeof(line), "PEAK %u  OK BACK", (unsigned)probe.peak);
    OLED_DrawCompactLine(6U, 0U, line);
  }
  OLED_EndFrame();
}

static void StartDecode(void)
{
  memset(&probe, 0, sizeof(probe));
  FRESULT result = FileBrowser_OpenSelected(&USERFile);
  if (result == FR_OK)
  {
    result = MP3Decoder_Begin(&USERFile);
    if (result == FR_OK)
    {
      state = DECODING;
      ShowList("DECODING");
      return;
    }
    (void)f_close(&USERFile);
  }
  ShowDecodeResult(result);
}

static void PollDecode(void)
{
  /* 每轮只取一帧。先验证真实 PCM 和计算耗时，暂不启动 I2S 或打开功放。 */
  MP3Frame decoded;
  FRESULT result;
  MP3Status status = MP3Decoder_Next(&decoded, &result);
  if (status == MP3_FRAME_READY)
  {
    probe.last = decoded;
    probe.last.pcm = NULL;  /* 结果页只保存参数，不能持有共享区内的样本指针。 */
    ++probe.frames;
    if (decoded.decode_ms > probe.max_ms)
    {
      probe.max_ms = decoded.decode_ms;
    }
    for (unsigned i = 0U; i < decoded.samples_per_channel * decoded.channels; ++i)
    {
      int value = decoded.pcm[i];
      unsigned magnitude = (unsigned)(value < 0 ? -value : value);
      if (magnitude > probe.peak)
      {
        probe.peak = (uint16_t)magnitude;
      }
    }
    if (probe.frames < PROBE_FRAMES)
    {
      return;
    }
  }
  else if (status != MP3_END)
  {
    probe.frames = 0U;
  }
  MP3Decoder_End();
  /* f_close 释放文件对象，优先显示读卡时的原始错误码。 */
  FRESULT closed = f_close(&USERFile);
  ShowDecodeResult(result != FR_OK ? result : closed);
}

static uint32_t displayed_seconds;

static void ShowPlayback(bool first)
{
  char time[24];
  char volume[16];
  displayed_seconds = AudioPlayer_Seconds();
  snprintf(time, sizeof(time), "%02lu:%02lu", (unsigned long)(displayed_seconds / 60U),
           (unsigned long)(displayed_seconds % 60U));
  snprintf(volume, sizeof(volume), "VOL %u/%u", (unsigned)AudioPlayer_GetLevel(),
           AUDIO_PLAYER_MAX_LEVEL);
  const char *label = AudioPlayer_IsPaused() ? " PAUSED" : " PLAYING";
  if (!first)
  {
    /* 软件 I2C 整屏刷新耗时较长，音频运行中只更新顶部两页。 */
    OLED_UpdateHeader(label, time, volume);
    return;
  }
  OLED_BeginFrame();
  OLED_DrawHeader(label, time, volume);
  char rows[3][TITLE_COLUMNS + 1U];
  const uint8_t lines = SplitTitle(Selected(), rows, 3U);
  for (uint8_t i = 0U; i < lines; ++i)
  {
    OLED_DrawCompactLine(OLED_BODY_FIRST_LINE + i, 0U, rows[i]);
  }
  char bottom[32];
  snprintf(bottom, sizeof(bottom), "%luHz  HOLD OK:STOP", (unsigned long)AudioPlayer_Rate());
  OLED_DrawCompactLine(6U, 0U, bottom);
  OLED_EndFrame();
}

static void ReturnFromPlayback(PlayerState result)
{
  /* 播放期间 USERFile 由播放器独占。DMA 停止且解码器归还共享区后再关闭文件。 */
  FRESULT closed = f_close(&USERFile);
  const char *notice = NULL;
  if (result == PLAYER_FILE_ERROR || closed != FR_OK)
  {
    notice = "TF READ ERR";
  }
  else if (result == PLAYER_MP3_ERROR)
  {
    notice = "MP3 ERROR";
  }
  else if (result == PLAYER_I2S_ERROR)
  {
    notice = "I2S ERROR";
  }
  else if (AudioPlayer_Underruns() != 0U)
  {
    notice = "UNDERRUN";
  }
  state = BROWSING;
  ShowList(notice);
  Buttons_Init();
}

static void StartPlayback(void)
{
  if (FileBrowser_OpenSelected(&USERFile) != FR_OK)
  {
    ShowList("TF OPEN ERR");
    return;
  }
  PlayerState result = AudioPlayer_Start(&USERFile);
  if (result != PLAYER_RUNNING)
  {
    ReturnFromPlayback(result);
    return;
  }
  state = PLAYING;
  ShowPlayback(true);
}

static void PollPlayback(Button key)
{
  const uint8_t volume = AudioPlayer_GetLevel();
  if (key == BUTTON_CONFIRM_LONG)
  {
    AudioPlayer_RequestStop();
  }
  else if (key == BUTTON_CONFIRM_DOUBLE)
  {
    AudioPlayer_TogglePause();
  }
  else if (key == BUTTON_UP && volume < AUDIO_PLAYER_MAX_LEVEL)
  {
    AudioPlayer_SetLevel(volume + 1U);
  }
  else if (key == BUTTON_DOWN && volume > 0U)
  {
    AudioPlayer_SetLevel(volume - 1U);
  }
  PlayerState result = AudioPlayer_Poll();
  if (result != PLAYER_RUNNING)
  {
    ReturnFromPlayback(result);
  }
  else if (key == BUTTON_CONFIRM_DOUBLE || volume != AudioPlayer_GetLevel() ||
           displayed_seconds != AudioPlayer_Seconds())
  {
    ShowPlayback(false);
  }
}

/* 无卡时保留第四行的 TF 初始化结果，方便单独排查音频输出。 */
static void ShowTestReady(bool error)
{
  OLED_ShowString(1U, 1U, error ? "I2S ERROR       " : "I2S TEST READY  ");
  OLED_ShowString(2U, 1U, "DOUBLE OK: TONE ");
  OLED_ShowString(3U, 1U, "500 Hz    3 SEC ");
}

static void ReturnFromTest(bool error)
{
  testing = false;
  if (state == NO_CARD)
  {
    ShowTestReady(error);
  }
  else if (state == ERROR_SCREEN)
  {
    ShowError(directory_error);
    if (error)
    {
      OLED_ShowString(3U, 1U, "I2S ERROR");
    }
  }
  else
  {
    ShowList(error ? "I2S ERROR" : NULL);
  }
  /* 丢弃试音结束时尚未判定的单击，避免松手后误进文件夹。 */
  Buttons_Init();
}

static void StartTest(void)
{
  /* 先画提示再启 DMA，试音期间只改音量数字，不读卡、不改变原光标。 */
  OLED_ShowString(1U, 1U, "I2S TEST  500 Hz");
  OLED_ShowString(2U, 1U, "VOL:  /4   3 SEC");
  OLED_ShowString(3U, 1U, "UP/DN   OK: STOP");
  if (state != NO_CARD)
  {
    OLED_ShowString(4U, 1U, "                ");
  }
  testing = AudioTest_Start();
  if (!testing)
  {
    ReturnFromTest(true);
    return;
  }
  OLED_ShowNum(2U, 6U, AudioTest_GetLevel(), 1U);
}

static void PollTest(Button key)
{
  const AudioTest_State status = AudioTest_Poll();
  if (status != AUDIO_TEST_RUNNING)
  {
    ReturnFromTest(status == AUDIO_TEST_ERROR);
    return;
  }
  /* 试音中按下确认键即请求停止，不必等待双击窗口结束。 */
  if (Buttons_ConfirmPressed())
  {
    AudioTest_RequestStop();
    return;
  }
  const uint8_t volume = AudioTest_GetLevel();
  if (key == BUTTON_UP && volume < AUDIO_TEST_MAX_LEVEL)
  {
    AudioTest_SetLevel(volume + 1U);
  }
  else if (key == BUTTON_DOWN && volume > 0U)
  {
    AudioTest_SetLevel(volume - 1U);
  }
  if (AudioTest_GetLevel() != volume)
  {
    OLED_ShowNum(2U, 6U, AudioTest_GetLevel(), 1U);
  }
}

void MusicBrowser_Start(void)
{
  started_at = HAL_GetTick();
  state = WAIT_MIC_RESULT;
}

void MusicBrowser_Poll(void)
{
  if (state == STOPPED)
  {
    return;
  }
  if (state == WAIT_MIC_RESULT)
  {
    if (HAL_GetTick() - started_at < MIC_RESULT_MS)
    {
      return;
    }
    if (TF_Card_GetInfo()->type == TF_CARD_UNKNOWN)
    {
      state = NO_CARD;
      ShowTestReady(false);
    }
    else
    {
      OLED_Clear();
      OLED_ShowString(1U, 1U, "READING ROOT...");
      RefreshList(FileBrowser_Open());
    }
    Buttons_Init();
    return;
  }

  const Button key = Buttons_Poll();
  if (testing)
  {
    PollTest(key);
    return;
  }
  if (state == PLAYING)
  {
    PollPlayback(key);
    return;
  }
  if (state == DECODING)
  {
    PollDecode();
    return;
  }
  if (state == DECODE_RESULT)
  {
    if (key == BUTTON_CONFIRM || key == BUTTON_CONFIRM_LONG)
    {
      state = BROWSING;
      ShowList(NULL);
    }
    return;
  }
  /* 列表双击播放，详情页双击保留原有的静音解码测试。 */
  if (key == BUTTON_CONFIRM_DOUBLE)
  {
    const FileEntry *item = state == BROWSING ? Selected() : NULL;
    if (state == DETAILS)
    {
      StartDecode();
    }
    else if (item != NULL && !item->folder)
    {
      StartPlayback();
    }
    else
    {
      StartTest();
    }
    return;
  }
  if (key == BUTTON_NONE)
  {
    return;
  }
  if (state == BROWSING)
  {
    HandleList(key);
  }
  else if (state == DETAILS)
  {
    HandleDetails(key);
  }
  else if (state == ERROR_SCREEN && key == BUTTON_CONFIRM)
  {
    RefreshList(FileBrowser_Open());
  }
}
