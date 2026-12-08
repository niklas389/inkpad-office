// Diagnostics for the home gesture (M1.6). Plain POSIX so it also runs in a forked
// child next to the stock home screen.
#pragma once
#include <cstdio>

// Writes "pid cmdline" for every process whose command line contains ".app".
void diagProcs(FILE *out, const char *tag);
// Reads all pending /dev/kmsg records from fd and writes the relevant ones.
// Returns the number of lines that mention the global request (ev=149).
int diagDrainKmsg(int fd, FILE *out);
// Forks a child that logs kmsg and process lists to path for the given time.
void diagForkLogger(const char *path, int seconds);
