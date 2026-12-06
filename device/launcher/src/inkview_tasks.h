// InkView task API used by the launcher. Declared here because no SDK header for
// firmware 6.11 is available. Signatures checked against the stock home screen's
// (bookshelf.app) call sites, firmware 6.11.1437.
#pragma once

#ifdef INKPAD_DEVICE
extern "C" {
int NewTask(const char *path, char *const args[], const char *appname, const char *name,
            struct ibitmap_s *icon, unsigned int flags);
void OpenBook(const char *path, const char *parameters, int flags);
int FindTaskByAppName(const char *appname);   // -1 if not running
int SetActiveTask(int task, int subtask);
int PanelHeight(void);                       // height of the system status bar
int GetCurrentTask(void);                    // this process' task id
void GetActiveTask(int *task, int *subtask); // task in front; either pointer may be NULL
// Sends a command to monitor: hw_ipcrequest(cmd, param, 0, 0, 0, 100).
// The stock home sends 0x600 (MSG_START_SERVICES) once after its first frame; monitor
// then starts taskmgr.app (home gesture), reader_controller.app, control_panel_mgr.app
// and taskmgr_visualizer.app.
void iv_ipc_cmd(int cmd, int param);
// Theme resource (icons). Layout as in the SDK: width, height, depth, scanline (all
// unsigned short), then pixel rows. Returns deflt if the name is not in the theme.
typedef struct ibitmap_s {
    unsigned short width, height, depth, scanline;
    unsigned char data[];
} ibitmap;
ibitmap *GetResource(const char *name, ibitmap *deflt);
}
#endif

// Global gestures (libinkview, process-local table of 2 entries {state, action, ...}).
// The stock home sets them right after InitInkview (bookshelf.app 0x84338):
// state(0,1), state(1,1), action(1,3). M6.2: gesture 1 = swipe up and hold, action 3 =
// task manager (inferred, not confirmed).
extern "C" void iv_global_gesture_set_state(int gesture, int state);
extern "C" void iv_global_gesture_set_action(int gesture, int action);
