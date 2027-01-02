#include "hook.h"
#include <stdarg.h>
#include <stdio.h>

wchar_t plugin_dir[MAX_PATH];

static SRWLOCK g_log_lock = SRWLOCK_INIT;
static FILE *g_log;

void plugin_open_log(const wchar_t *path)
{
    g_log = _wfopen(path, L"wb");
}

void plugin_log(const char *fmt, ...)
{
    va_list ap;
    AcquireSRWLockExclusive(&g_log_lock);
    if (g_log) {
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        fflush(g_log);
    }
    ReleaseSRWLockExclusive(&g_log_lock);
}

void plugin_patch(void *slot, void *fn)
{
    DWORD old;
    VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old);
    *(void **)slot = fn;
    VirtualProtect(slot, sizeof(void *), old, &old);
}
