#ifndef FILE_BROWSER_H
#define FILE_BROWSER_H

#include "ff.h"
#include <stdbool.h>
#include <stdint.h>

/* 保留完整的 GBK 名称。文件夹和 MP3 都从 1 开始连续编号。 */
typedef struct
{
  char name[_MAX_LFN + 1U];
  FSIZE_t size;
  bool folder;
} FileEntry;

typedef struct
{
  const char *path;
  uint32_t current;
  uint32_t total;
  uint8_t depth;
} FileList;

/* 只在主循环调用。进入、返回和移动后需重新获取列表项指针。 */
FRESULT FileBrowser_Open(void);
const FileList *FileBrowser_List(void);
const FileEntry *FileBrowser_Item(uint32_t number);
FRESULT FileBrowser_Move(bool down);
FRESULT FileBrowser_Enter(void);
FRESULT FileBrowser_Back(void);
/* 成功后由调用者用 f_close 关闭文件。 */
FRESULT FileBrowser_OpenSelected(FIL *file);
FRESULT FileBrowser_ReadHead(void);

#define FILE_BROWSER_MAX_DEPTH 8U

#endif /* FILE_BROWSER_H */
