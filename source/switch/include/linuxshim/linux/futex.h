// Copied from the TCS port (lswtcs-nx), source/switch/include/linuxshim/linux/futex.h, on 27 November 2026.
// Switch: the futex constants Xenia's Linux mutex uses (implemented by syscall() in
// switch/source/linux_shim.cpp on top of svcWaitForAddress / svcSignalToAddress).
#pragma once
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
#define FUTEX_PRIVATE_FLAG 128
#define FUTEX_WAIT_PRIVATE (FUTEX_WAIT | FUTEX_PRIVATE_FLAG)
#define FUTEX_WAKE_PRIVATE (FUTEX_WAKE | FUTEX_PRIVATE_FLAG)
