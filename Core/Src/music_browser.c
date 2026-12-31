#include "music_browser.h"

#include "buttons.h"
#include "file_browser.h"
#include "oled.h"
#include "tf_card.h"

#include <stdio.h>
#include <string.h>

#define MIC_RESULT_MS 3000U
#define TITLE_ROWS OLED_BODY_ROWS
#define TITLE_COLUMNS 20U

static uint32_t started_at;
static FRESULT read_result;
static enum { STOPPED, WAIT_MIC_RESULT, BROWSING, DETAILS, ERROR_SCREEN } state;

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
  else if (key == BUTTON_CONFIRM_DOUBLE && item != NULL && !item->folder)
  {
    /* 预留播放入口，当前固件不会启动解码器。 */
    ShowList("PLAY N/A");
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
    OLED_Clear();
    OLED_ShowString(1U, 1U, "READING ROOT...");
    RefreshList(FileBrowser_Open());
    Buttons_Init();
    return;
  }

  const Button key = Buttons_Poll();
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
