#include <windows.h>
#include <stdio.h>
#include "log.h"

static WCHAR g_LogPath[MAX_PATH] = L"C:\\ProgramData\\T650Ptp\\driver.log";
static CRITICAL_SECTION g_LogLock;
static BOOL g_LogInit = FALSE;

VOID T650LogInit(_In_ PCWSTR path)
{
    if (g_LogInit)
        return;
    if (path)
        wcscpy_s(g_LogPath, MAX_PATH, path);
    InitializeCriticalSection(&g_LogLock);
    g_LogInit = TRUE;
    /* ensure directory exists */
    {
        WCHAR dir[MAX_PATH];
        wcscpy_s(dir, MAX_PATH, g_LogPath);
        WCHAR *s = wcsrchr(dir, L'\\');
        if (s) { *s = 0; CreateDirectoryW(dir, NULL); }
    }
}

VOID T650Log(_In_ PCWSTR fmt, ...)
{
    WCHAR line[1024];
    va_list ap;
    FILE *f;
    SYSTEMTIME st;

    if (!g_LogInit)
        T650LogInit(NULL);
    EnterCriticalSection(&g_LogLock);
    va_start(ap, fmt);
    vswprintf_s(line, ARRAYSIZE(line), fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    if (_wfopen_s(&f, g_LogPath, L"a") == 0 && f) {
        fwprintf(f, L"%02d:%02d:%02d.%03d %s\n",
                 st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, line);
        fclose(f);
    }
    OutputDebugStringW(line);
    LeaveCriticalSection(&g_LogLock);
}
