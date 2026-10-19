#include <windows.h>
#include <stdio.h>
#include <share.h>
#include <sys/stat.h>
#include <wchar.h>
#include "log.h"

static WCHAR g_LogPath[MAX_PATH] = L"C:\\ProgramData\\T650Ptp\\driver.log";
static FILE *g_LogFile;
static CRITICAL_SECTION g_LogLock;   /* enqueue only - never held over I/O */
static volatile LONG g_LogInit;      /* 0=uninit 1=initing 2=ready */
static HANDLE g_LogEvent;            /* writer wake */
static HANDLE g_LogThread;
static volatile LONG g_LogStop;

/* rotate before the file grows unbounded - every append used to cost a
 * fresh fopen/fclose of whatever size it had reached, which turned into
 * real stalls (and the stall -> flicker -> more transitions -> more log
 * writes feedback loop) once the file hit hundreds of MB on some PCs */
#define LOG_MAX_BYTES (8 * 1024 * 1024)

/* bounded line queue: producers never touch the file, so AV-filtered or
 * otherwise slow writes can no longer stall the touch input path; when
 * the queue is full the line is dropped (and counted) rather than
 * blocking a reader/watchdog thread */
#define LOG_QUEUE   192
#define LOG_LINE    512
static WCHAR g_LogQ[LOG_QUEUE][LOG_LINE];
static ULONG g_QHead, g_QTail;
static volatile LONG g_QDrops;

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

#pragma warning(push)
#pragma warning(disable:4702)   /* intentional infinite writer loop */
static DWORD WINAPI
LogWriter(_In_opt_ PVOID arg)
{
    UNREFERENCED_PARAMETER(arg);
    for (;;) {
        if (g_LogEvent)
            WaitForSingleObject(g_LogEvent, 5000);   /* periodic flush too */
        else
            Sleep(5000);
        for (;;) {
            WCHAR line[LOG_LINE];
            LONG drops;
            EnterCriticalSection(&g_LogLock);
            if (g_QHead == g_QTail) {
                LeaveCriticalSection(&g_LogLock);
                break;
            }
            wcscpy_s(line, LOG_LINE, g_LogQ[g_QHead % LOG_QUEUE]);
            g_QHead++;
            drops = g_QDrops;
            LeaveCriticalSection(&g_LogLock);
            if (g_LogFile) {
                RotateIfOversize();
                if (g_LogFile)
                    fwprintf(g_LogFile, L"%s\n", line);
            }
            OutputDebugStringW(line);
            if (drops && g_LogFile) {
                fwprintf(g_LogFile, L"(%lu log lines dropped - queue full)\n",
                         drops);
                InterlockedExchange(&g_QDrops, 0);
            }
        }
        if (g_LogFile)
            fflush(g_LogFile);   /* once per drain, not per line */
        if (g_LogStop)
            break;
    }
    return 0;
}
#pragma warning(pop)

VOID T650LogInit(_In_ PCWSTR path)
{
    if (InterlockedCompareExchange(&g_LogInit, 1, 0) != 0)
        return;                 /* already initialized or initializing */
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

    /* Driver cleanup joins the writer before the DLL can be unloaded. */
    g_LogEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (g_LogEvent)
        g_LogThread = CreateThread(NULL, 0, LogWriter, NULL, 0, NULL);
    InterlockedExchange(&g_LogInit, 2);         /* fully up */
}

VOID T650LogShutdown(VOID)
{
    if (InterlockedCompareExchange(&g_LogInit, 3, 2) != 2) return;
    InterlockedExchange(&g_LogStop, 1);
    if (g_LogEvent) SetEvent(g_LogEvent);
    if (g_LogThread) {
        WaitForSingleObject(g_LogThread, INFINITE);
        CloseHandle(g_LogThread);
    }
    if (g_LogFile) { fclose(g_LogFile); g_LogFile = NULL; }
    if (g_LogEvent) CloseHandle(g_LogEvent);
    DeleteCriticalSection(&g_LogLock);
}

VOID T650Log(_In_ PCWSTR fmt, ...)
{
    WCHAR line[LOG_LINE];
    va_list ap;
    SYSTEMTIME st;

    if (g_LogInit == 0)
        T650LogInit(NULL);
    if (g_LogInit != 2)
        return;                 /* another thread is still initializing */
    va_start(ap, fmt);
    vswprintf_s(line, LOG_LINE, fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    EnterCriticalSection(&g_LogLock);
    if (g_QTail - g_QHead < LOG_QUEUE) {
        _snwprintf_s(g_LogQ[g_QTail % LOG_QUEUE], LOG_LINE, _TRUNCATE,
                     L"%02d:%02d:%02d.%03d %s",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, line);
        g_QTail++;
    } else {
        InterlockedIncrement(&g_QDrops);
    }
    LeaveCriticalSection(&g_LogLock);
    if (g_LogEvent)
        SetEvent(g_LogEvent);
}
