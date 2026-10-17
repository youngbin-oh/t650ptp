#include <windows.h>
#include <stdio.h>
#include <share.h>
#include <sys/stat.h>
#include <wchar.h>
#include "log.h"

static WCHAR g_LogPath[MAX_PATH] = L"C:\\ProgramData\\T650Ptp\\driver.log";
static FILE *g_LogFile;
static CRITICAL_SECTION g_LogLock;
static BOOL g_LogInit = FALSE;

/* rotate before the file grows unbounded - every append used to cost a
 * fresh fopen/fclose of whatever size it had reached, which turned into
 * real stalls (and the stall -> flicker -> more transitions -> more log
 * writes feedback loop) once the file hit hundreds of MB on some PCs */
#define LOG_MAX_BYTES (8 * 1024 * 1024)

VOID T650LogInit(_In_ PCWSTR path)
{
    if (g_LogInit)
        return;
    if (path)
        wcscpy_s(g_LogPath, MAX_PATH, path);
    InitializeCriticalSection(&g_LogLock);

    /* ensure directory exists */
    {
        WCHAR dir[MAX_PATH];
        wcscpy_s(dir, MAX_PATH, g_LogPath);
        WCHAR *s = wcsrchr(dir, L'\\');
        if (s) { *s = 0; CreateDirectoryW(dir, NULL); }
    }

    /* rotate an oversized log */
    {
        struct _stat64 st;
        if (_wstat64(g_LogPath, &st) == 0 && st.st_size > LOG_MAX_BYTES) {
            WCHAR old[MAX_PATH];
            swprintf_s(old, MAX_PATH, L"%s.old", g_LogPath);
            MoveFileExW(g_LogPath, old,
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
        }
    }

    /* _SH_DENYNO so Get-Content/tail can read while we hold the file open */
    g_LogFile = _wfsopen(g_LogPath, L"a", _SH_DENYNO);

    g_LogInit = TRUE;
}

static VOID RotateIfOversize(VOID)
{
    if (g_LogFile && _ftelli64(g_LogFile) > LOG_MAX_BYTES) {
        WCHAR old[MAX_PATH];
        fclose(g_LogFile);
        g_LogFile = NULL;
        swprintf_s(old, MAX_PATH, L"%s.old", g_LogPath);
        MoveFileExW(g_LogPath, old,
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
        g_LogFile = _wfsopen(g_LogPath, L"a", _SH_DENYNO);
    }
}

VOID T650Log(_In_ PCWSTR fmt, ...)
{
    WCHAR line[1024];
    va_list ap;
    SYSTEMTIME st;

    if (!g_LogInit)
        T650LogInit(NULL);
    EnterCriticalSection(&g_LogLock);
    va_start(ap, fmt);
    vswprintf_s(line, ARRAYSIZE(line), fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    if (g_LogFile) {
        RotateIfOversize();
        if (g_LogFile) {
            fwprintf(g_LogFile, L"%02d:%02d:%02d.%03d %s\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, line);
            fflush(g_LogFile);
        }
    }
    OutputDebugStringW(line);
    LeaveCriticalSection(&g_LogLock);
}
