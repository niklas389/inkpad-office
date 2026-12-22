/*
 * Minimal InkView declarations used by the Obsidian bridge. Signatures match
 * the public PocketBook SDK 6.5 inkview.h; the canvas layout and touch record
 * were checked on the InkPad One by InkPad Notes (firmware 6.11).
 */
#ifndef IV_H
#define IV_H

typedef int (*iv_handler)(int type, int par1, int par2);
typedef void (*iv_timerproc)(void);
typedef void (*iv_keyboardhandler)(char *text);
typedef struct ifont_s ifont;
typedef struct icanvas_s {
    int width, height, scanline, depth, clipx1, clipx2, clipy1, clipy2;
    unsigned char *addr;
} icanvas;

#define EVT_INIT 21
#define EVT_EXIT 22
#define EVT_SHOW 23
#define EVT_HIDE 24
#define EVT_FOREGROUND 151
#define EVT_BACKGROUND 152
#define EVT_POINTERUP 29
#define EVT_POINTERDOWN 30
#define EVT_POINTERMOVE 31
#define EVT_POINTERDRAG 44
#define EVT_MTSYNC 39

#define BLACK 0x000000
#define WHITE 0xffffff

void InkViewMain(iv_handler h);
void CloseApp(void);
int ScreenWidth(void);
int ScreenHeight(void);
int PanelHeight(void);
icanvas *GetCanvas(void);

void FillArea(int x, int y, int w, int h, int color);
void DrawRect(int x, int y, int w, int h, int color);
ifont *OpenFont(const char *name, int size, int aa);
void SetFont(const ifont *font, int color);
void DrawString(int x, int y, const char *s);

void FullUpdate(void);
void PartialUpdate(int x, int y, int w, int h);
void PartialUpdateBW(int x, int y, int w, int h);
void DynamicUpdate(int x, int y, int w, int h);
void DynamicUpdateBW(int x, int y, int w, int h);
void DynamicUpdateA2(int x, int y, int w, int h);

unsigned int GetTouchContainerLength(unsigned int index);
void *GetLastTouchSection(unsigned int index);
void *GetTouchSection(unsigned int index, unsigned int section);

void SetHardTimer(const char *name, iv_timerproc tproc, int ms);
void OpenKeyboard(const char *title, char *buffer, int maxlen, int flags, iv_keyboardhandler hproc);

#endif
