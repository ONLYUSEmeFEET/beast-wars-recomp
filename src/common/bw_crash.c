#include "common/bw_crash.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

static char s_crash_path[512] = "beastwars_crash.log";
static char s_launcher_log_path[512] = "";

static void write_crash_record(FILE* f, EXCEPTION_POINTERS* ep) {
    EXCEPTION_RECORD* er = ep ? ep->ExceptionRecord : NULL;
    CONTEXT* ctx = ep ? ep->ContextRecord : NULL;
    fprintf(f, "=== BEAST WARS RECOMP CRASH ===\n");
    if (er) {
        fprintf(f, "Code=0x%08lX Addr=0x%08lX Flags=0x%08lX\n",
                (unsigned long)er->ExceptionCode,
                (unsigned long)(uintptr_t)er->ExceptionAddress,
                (unsigned long)er->ExceptionFlags);
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            fprintf(f, "AV op=%lu target=0x%08lX\n",
                    (unsigned long)er->ExceptionInformation[0],
                    (unsigned long)er->ExceptionInformation[1]);
        }
    }
    if (ctx) {
        fprintf(f, "EIP=0x%08lX ESP=0x%08lX EBP=0x%08lX\n",
                (unsigned long)ctx->Eip, (unsigned long)ctx->Esp, (unsigned long)ctx->Ebp);
        fprintf(f, "EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX ESI=0x%08lX EDI=0x%08lX\n",
                (unsigned long)ctx->Eax, (unsigned long)ctx->Ebx,
                (unsigned long)ctx->Ecx, (unsigned long)ctx->Edx,
                (unsigned long)ctx->Esi, (unsigned long)ctx->Edi);

        /* Scan stack for BW.EXE .text return addresses (0x00401000..0x004AA000) so crashes always show exact caller chain */
        fprintf(f, "BW_STACK_TRACE:");
        const DWORD* sp = (const DWORD*)(uintptr_t)ctx->Esp;
        int found = 0;
        for (int i = 0; i < 128 && found < 16; i++) {
            if (IsBadReadPtr(&sp[i], sizeof(DWORD))) break;
            DWORD val = sp[i];
            if (val >= 0x00401000u && val < 0x004AA000u) {
                fprintf(f, " 0x%08lX", (unsigned long)val);
                found++;
            }
        }
        fprintf(f, "\n");
    }
    fflush(f);
}

static LONG WINAPI bw_unhandled_exception(EXCEPTION_POINTERS* ep) {
    FILE* f = fopen(s_crash_path, "a");
    if (f) {
        write_crash_record(f, ep);
        fclose(f);
    }
    if (s_launcher_log_path[0]) {
        FILE* lf = fopen(s_launcher_log_path, "a");
        if (lf) {
            write_crash_record(lf, ep);
            fclose(lf);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void bw_crash_install(const char* log_dir) {
    if (log_dir && log_dir[0]) {
        snprintf(s_crash_path, sizeof(s_crash_path), "%s\\beastwars_crash.log", log_dir);
        snprintf(s_launcher_log_path, sizeof(s_launcher_log_path), "%s\\bw_launcher.log", log_dir);
    }
    SetUnhandledExceptionFilter(bw_unhandled_exception);
}
