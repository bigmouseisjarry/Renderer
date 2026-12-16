#include "CrashHandler.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstdlib>
#pragma comment(lib, "dbghelp.lib")

static LONG WINAPI ToyCrashHandler(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize(proc, nullptr, TRUE);
    void* stack[62];
    WORD n = CaptureStackBackTrace(0, 62, stack, nullptr);
    SYMBOL_INFO* sym = (SYMBOL_INFO*)calloc(1, sizeof(SYMBOL_INFO) + 256);
    sym->MaxNameLen = 255; sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    fprintf(stderr, "\n=== TOY CRASH 0x%08lX at %p ===\n",
        (unsigned long)ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
    for (WORD i = 0; i < n; i++)
    {
        DWORD64 disp = 0;
        if (SymFromAddr(proc, (DWORD64)stack[i], &disp, sym))
            fprintf(stderr, "  #%u %s+0x%llx [%p]\n", i, sym->Name, (unsigned long long)disp, stack[i]);
        else
            fprintf(stderr, "  #%u %p\n", i, stack[i]);
    }
    fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;   // 交还系统默认处理（进程照常终止，栈已落盘）
}

void RegisterToyCrashHandler()
{
    AddVectoredExceptionHandler(1, ToyCrashHandler);
}
