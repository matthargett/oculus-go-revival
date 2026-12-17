#pragma once
#include "gamepad.h"
#include <signal.h>

extern volatile sig_atomic_t stopped;
int64_t milliseconds(void);
bool check_dump(const char *, bool (*)(FILE *, const char *), const char *);
int create_gamepad(enum model, bool pose);
void send_gamepad(int fd, const struct gamepad *, bool pose);
int create_mouse(void);
void send_mouse(int fd, struct change c);
int exercise_launcher(int argc, char **argv);
int bridge_service(int argc, char **argv);
