#include "file_browser.h"
#include "fatfs.h"
#include "tf_card.h"

#include <string.h>

#if !_USE_LFN || _LFN_UNICODE || _CODE_PAGE != 936
#error "File browser requires FatFs long filenames in CP936"
#endif

/* 缓存 16 项，覆盖四个完整的 OLED 页面。目录再大也不需要为每首歌分配内存。 */
#define CACHE_SIZE 16U

typedef struct
{
  size_t path_length;
  uint32_t cursor;
} Parent;

static Parent parents[FILE_BROWSER_MAX_DEPTH];
/* 盘符、各级目录和末尾文件名共用一份缓冲，每级留一个分隔符。 */
static char path[4U + (FILE_BROWSER_MAX_DEPTH + 1U) * (_MAX_LFN + 1U)];
static FileList list;
static uint32_t folders;
static FileEntry items[CACHE_SIZE];
static uint32_t cache_first;
static FILINFO info;
static uint8_t file_head[TF_SECTOR_SIZE];

const FileList *FileBrowser_List(void)
{
  return &list;
}

const FileEntry *FileBrowser_Item(uint32_t number)
{
  if (cache_first == 0U || number < cache_first || number > list.total ||
      number - cache_first >= CACHE_SIZE)
  {
    return NULL;
  }
  return &items[number - cache_first];
}

static bool IsMP3(const char *name)
{
  const size_t length = strlen(name);
  if (length < 4U)
  {
    return false;
  }
  const char *ext = name + length - 4U;
  return ext[0] == '.' && (ext[1] == 'm' || ext[1] == 'M') &&
         (ext[2] == 'p' || ext[2] == 'P') && ext[3] == '3';
}

/* f_readdir 每次取当前层的一项，FR_OK 且名字为空才是目录末尾。
 * 这里只判断属性，不打开遇到的子目录。隐藏、系统和非 MP3 文件不占列表序号。 */
static FRESULT NextVisible(DIR *dir)
{
  for (;;)
  {
    FRESULT result = f_readdir(dir, &info);
    if (result != FR_OK || info.fname[0] == '\0')
    {
      return result;
    }
    if ((info.fattrib & (AM_HID | AM_SYS)) != 0U ||
        strcmp(info.fname, ".") == 0 || strcmp(info.fname, "..") == 0)
    {
      continue;
    }
    if ((info.fattrib & AM_DIR) != 0U || IsMP3(info.fname))
    {
      return FR_OK;
    }
  }
}

/* 当前目录的文件夹排在 MP3 前面，两组内部均沿用 FatFs 的读取顺序。
 * 已知文件夹数量后，即使磁盘上的两类条目交错，也能直接算出显示序号。 */
static FRESULT LoadBlock(uint32_t number)
{
  const uint32_t first = number - (number - 1U) % CACHE_SIZE;
  if (first == cache_first)
  {
    return FR_OK;
  }
  DIR dir;
  FRESULT result = f_opendir(&dir, path);
  if (result != FR_OK)
  {
    return result;
  }

  cache_first = 0U;
  const uint32_t wanted = list.total - first + 1U < CACHE_SIZE ?
                          list.total - first + 1U : CACHE_SIZE;
  uint32_t found = 0U;
  uint32_t folder_number = 0U;
  uint32_t song_number = folders;
  while (found < wanted)
  {
    result = NextVisible(&dir);
    if (result != FR_OK || info.fname[0] == '\0')
    {
      break;
    }
    const bool folder = (info.fattrib & AM_DIR) != 0U;
    const uint32_t index = folder ? ++folder_number : ++song_number;
    if (index >= first && index - first < wanted)
    {
      FileEntry *item = &items[index - first];
      strcpy(item->name, info.fname);
      item->size = info.fsize;
      item->folder = folder;
      ++found;
    }
  }
  /* 提前取够一组也要关闭目录。数量不符时不能把上一层残留的条目交给界面。 */
  FRESULT closed = f_closedir(&dir);
  if (result != FR_OK || closed != FR_OK)
  {
    return result != FR_OK ? result : closed;
  }
  if (found != wanted)
  {
    return FR_NO_FILE;
  }
  cache_first = first;
  return FR_OK;
}

static FRESULT OpenLevel(uint32_t cursor)
{
  /* path 是带盘符的当前目录路径，f_opendir 成功后 dir 保存本次遍历位置。 */
  DIR dir;
  FRESULT result = f_opendir(&dir, path);
  if (result != FR_OK)
  {
    return result;
  }

  uint32_t count = 0U;
  uint32_t directories = 0U;
  while ((result = NextVisible(&dir)) == FR_OK && info.fname[0] != '\0')
  {
    ++count;
    if ((info.fattrib & AM_DIR) != 0U)
    {
      ++directories;
    }
  }
  FRESULT closed = f_closedir(&dir);
  if (result != FR_OK || closed != FR_OK)
  {
    return result != FR_OK ? result : closed;
  }

  cache_first = 0U;
  folders = directories;
  list.total = count;
  list.current = cursor > count ? count : cursor;
  /* 空目录是有效状态，保留返回父目录的能力。 */
  return count == 0U ? FR_OK : LoadBlock(list.current);
}

FRESULT FileBrowser_Open(void)
{
  if (retUSER != 0U)
  {
    return FR_INVALID_DRIVE;
  }
  /* USERPath 通常是 "0:/"，最后的 1 要求立即挂载。切换目录无需重新挂载。 */
  FRESULT result = f_mount(&USERFatFS, USERPath, 1U);
  if (result != FR_OK)
  {
    return result;
  }
  strcpy(path, USERPath);
  list = (FileList){.path = path};
  return OpenLevel(1U);
}

FRESULT FileBrowser_Move(bool down)
{
  if (list.total < 2U)
  {
    return FR_OK;
  }
  uint32_t next = down ? (list.current == list.total ? 1U : list.current + 1U)
                       : (list.current == 1U ? list.total : list.current - 1U);
  FRESULT result = LoadBlock(next);
  if (result == FR_OK)
  {
    list.current = next;
  }
  return result;
}

/* 路径只在进入子目录或实际打开文件时拼接，返回旧长度用于恢复。
 * 根目录自带斜杠，其他目录末尾不带斜杠。 */
static size_t AppendName(const char *name)
{
  const size_t length = strlen(path);
  size_t offset = length;
  if (path[length - 1U] != '/')
  {
    path[offset++] = '/';
  }
  strcpy(path + offset, name);
  return length;
}

FRESULT FileBrowser_Enter(void)
{
  const FileEntry *item = FileBrowser_Item(list.current);
  if (item == NULL || !item->folder || list.depth >= FILE_BROWSER_MAX_DEPTH)
  {
    return FR_INVALID_NAME;
  }
  /* 每层保存完整路径的截断位置和进入前的序号。页码、行号都能从序号还原。 */
  Parent *parent = &parents[list.depth];
  parent->cursor = list.current;
  parent->path_length = AppendName(item->name);
  FRESULT result = OpenLevel(1U);
  if (result == FR_OK)
  {
    ++list.depth;
  }
  else
  {
    path[parent->path_length] = '\0';
  }
  return result;
}

FRESULT FileBrowser_Back(void)
{
  if (list.depth == 0U)
  {
    return FR_OK;
  }
  const Parent *parent = &parents[--list.depth];
  path[parent->path_length] = '\0';
  return OpenLevel(parent->cursor);
}

FRESULT FileBrowser_OpenSelected(FIL *file)
{
  const FileEntry *item = FileBrowser_Item(list.current);
  if (item == NULL || item->folder)
  {
    return FR_INVALID_NAME;
  }
  /* FA_READ 只打开已有文件，不会创建、改写或截断。f_open 返回后即可恢复目录路径。 */
  const size_t length = AppendName(item->name);
  FRESULT result = f_open(file, path, FA_READ);
  path[length] = '\0';
  return result;
}

FRESULT FileBrowser_ReadHead(void)
{
  FRESULT result = FileBrowser_OpenSelected(&USERFile);
  if (result != FR_OK)
  {
    return result;
  }
  const FileEntry *item = FileBrowser_Item(list.current);
  /* 试读最多 512 字节。FR_OK 后还要核对实际字节数，空文件由界面单独提示。 */
  UINT bytes_read = 0U;
  const UINT expected = item->size < sizeof(file_head) ? (UINT)item->size : sizeof(file_head);
  result = f_read(&USERFile, file_head, sizeof(file_head), &bytes_read);
  FRESULT closed = f_close(&USERFile);
  if (result != FR_OK)
  {
    return result;
  }
  return bytes_read == expected ? closed : FR_INT_ERR;
}
