// InkView task API used by the launcher. Declared here because no SDK header for
// firmware 6.11 is available. Signatures checked against the stock home screen's
// (bookshelf.app) call sites, firmware 6.11.1437.
#pragma once

#ifdef INKPAD_DEVICE
extern "C" {
struct ibitmap_s;
int NewTask(const char *path, char *const args[], const char *appname, const char *name,
            struct ibitmap_s *icon, unsigned int flags);
void OpenBook(const char *path, const char *parameters, int flags);
int FindTaskByAppName(const char *appname);   // -1 if not running
int SetActiveTask(int task, int subtask);
int PanelHeight(void);                       // height of the system status bar
int GetCurrentTask(void);                    // this process' task id
void GetActiveTask(int *task, int *subtask); // task in front; either pointer may be NULL
// Sends monitor message 0x514 ("task initialized"). From the home PID, monitor logs
// "Bookshelf started, allowing all tasks restart"; it gates starting taskmgr.app,
// which handles the home gesture (global request 66).
void SignalTaskStarted(void);
}
#endif
