#pragma once
#include "../ui_host_abi.h"

// One inbox per process, owned by the single live Aurora window.
int wake_open(uint64_t host);
void wake_close(uint64_t host);
bool wake_next(HostEvent *event);
