#pragma once
#include <windows.h>
VOID T650LogShutdown(VOID);

/* Simple file logger for bring-up debugging inside wudfhost.            */
VOID T650Log(_In_ PCWSTR fmt, ...);
VOID T650LogInit(_In_ PCWSTR path);
