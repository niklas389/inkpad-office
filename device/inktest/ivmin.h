/*
 * Minimal InkView declarations used by inktest.
 * Signatures match the public PocketBook SDK 6.5 inkview.h. Only the functions
 * this test calls are declared, so the proprietary SDK headers are not needed.
 */
#ifndef IVMIN_H
#define IVMIN_H

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*iv_handler)(int type, int par1, int par2);
typedef void (*iv_timerproc)(void);
typedef struct ifont_s ifont;

#define EVT_INIT 21
#define EVT_EXIT 22
#define EVT_SHOW 23
#define EVT_KEYPRESS 25
#define EVT_POINTERUP 29
#define EVT_POINTERDOWN 30
#define EVT_POINTERMOVE 31
#define EVT_POINTERDRAG 44

#define BLACK 0x000000
#define DGRAY 0x555555
#define LGRAY 0xaaaaaa
#define WHITE 0xffffff

void InkViewMain(iv_handler h);
void CloseApp(void);
int ScreenWidth(void);
int ScreenHeight(void);

void ClearScreen(void);
void FillArea(int x, int y, int w, int h, int color);
void DrawRect(int x, int y, int w, int h, int color);
void DrawLine(int x1, int y1, int x2, int y2, int color);

ifont *OpenFont(const char *name, int size, int aa);
void SetFont(const ifont *font, int color);
void DrawString(int x, int y, const char *s);

void FullUpdate(void);
void PartialUpdate(int x, int y, int w, int h);
void PartialUpdateBW(int x, int y, int w, int h);
void DynamicUpdate(int x, int y, int w, int h);
void DynamicUpdateBW(int x, int y, int w, int h);
void DynamicUpdateA2(int x, int y, int w, int h);
void ExitUpdateA2(void);

/* Touch history kept by InkView (the system reads the input devices; apps
 * receive the data over IPC). Layout from SDK 6.5; verified on device by the
 * raw dump in inktest.log. */
typedef struct iv_mtinfo_s {
    _Bool active;
    int x;
    int y;
    int pressure;
    int devtype; /* 0 unknown, 1 capacitive (finger), 2 digitizer (pen) */
    long long timems;
} iv_mtinfo;
#define MT_SECTION_LEN 2
typedef iv_mtinfo iv_mtinfo_section[MT_SECTION_LEN];
unsigned int GetTouchContainerLength(unsigned int index);
iv_mtinfo_section *GetTouchSection(unsigned int index, unsigned int section);
iv_mtinfo_section *GetLastTouchSection(unsigned int index);

void SetHardTimer(const char *name, iv_timerproc tproc, int ms);
void ClearTimer(iv_timerproc tproc);

#ifdef __cplusplus
}
#endif
#endif
