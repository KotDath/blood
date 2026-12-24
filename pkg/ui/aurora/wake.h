#pragma once
#include "../ui_host_abi.h"

enum { AURORA_WINDOWS=4 };
int wake_open(uint64_t host);
void wake_close(uint64_t host);
bool wake_next(int port,HostEvent *event);
