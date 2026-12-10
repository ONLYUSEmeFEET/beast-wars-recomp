/*
 * BEASTRES.MWD 3D Model & Resource Override Hook (Phase 2)
 * Hooks BW.EXE MRLoadResource (VA 0x0048a310, Raw 0x089710) via 10-byte trampoline.
 * Loads FrogLord-exported mods/<pack>/mwd/<res_id>.{xar,xmr,vlo,wad,map,dat,bin}
 * directly into BW.EXE's MRAllocMem heap so skeletal animations & MRFreeMem stay 100% native.
 */
#include "mods/bw_mod_mwd.h"
#include "mods/bw_mod_manager.h"
#include "core/bw_mp_core.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef int   (__cdecl *MRLoadResourceFn)(uint32_t res_id);
typedef void* (__cdecl *MRAllocMemFn)(uint32_t size, const char* tag);

static uint8_t* s_mwd_tramp = NULL;

static int resolve_mwd_override(uint32_t res_id, char* out_path, size_t out_sz) {
    static const char* const k_exts[] = { "xar", "xmr", "vlo", "wad", "map", "dat", "bin" };
    char name[64];
    for (int i = 0; i < (int)(sizeof(k_exts) / sizeof(k_exts[0])); i++) {
        snprintf(name, sizeof(name), "%04x.%s", (unsigned)res_id, k_exts[i]);
        if (bw_mods_resolve_file("mwd", name, out_path, out_sz)) return 1;
    }
    return 0;
}

static int __cdecl hook_MRLoadResource(uint32_t res_id) {
    const BwRuntimeConfig* cfg = BwCore_GetConfig();
    if (cfg && cfg->mod_mwd_enabled && bw_mods_get_active_index() > 0 && res_id < 0x423u) {
        char path[600];
        if (resolve_mwd_override(res_id, path, sizeof(path))) {
            uint8_t* res_table = *(uint8_t**)0x00513638u;
            if (res_table) {
                FILE* f = fopen(path, "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    long fsz = ftell(f);
                    fseek(f, 0, SEEK_SET);
                    if (fsz > 0 && fsz < 32 * 1024 * 1024) {
                        uint32_t aligned = ((uint32_t)fsz + 0x7FFu) & ~0x7FFu;
                        MRAllocMemFn fn_alloc = (MRAllocMemFn)0x0047fb30u;
                        void* buf = fn_alloc(aligned, (const char*)0x004c4a0cu);
                        if (buf) {
                            memset(buf, 0, aligned);
                            if (fread(buf, 1, (size_t)fsz, f) == (size_t)fsz) {
                                fclose(f);
                                uint8_t* info = res_table + (res_id << 5);
                                *(uint32_t*)(info + 0x04) &= ~0x10u; /* Clear PP20 compressed bit */
                                *(void**)(info + 0x10)     = buf;
                                *(uint32_t*)(info + 0x18)  = (uint32_t)fsz;
                                *(uint32_t*)0x00513528u    = 0u;
                                *(uint32_t*)0x00513840u    = 0u;
                                BwCore_Log("[Mods-MWD] Overrode resource 0x%04X <- %s (%ld bytes)\n",
                                           (unsigned)res_id, path, fsz);
                                return 1;
                            }
                        }
                    }
                    fclose(f);
                }
            }
        }
    }
    return ((MRLoadResourceFn)s_mwd_tramp)(res_id);
}

void bw_mod_mwd_install_hooks(void) {
    /* MRLoadResource at VA 0x0048a310 (Raw 0x089710):
     *   c7 05 40 38 51 00 01 00 00 00   mov dword ptr [0x00513840], 1 */
    static const uint8_t k_exp[10] = {
        0xC7, 0x05, 0x40, 0x38, 0x51, 0x00, 0x01, 0x00, 0x00, 0x00
    };
    const uintptr_t va = 0x0048a310u;
    if (memcmp((const void*)va, k_exp, sizeof(k_exp)) != 0) {
        BwCore_Log("[Mods-MWD] MRLoadResource prologue mismatch at 0x0048a310 – hook skipped.\n");
        return;
    }

    s_mwd_tramp = (uint8_t*)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!s_mwd_tramp) return;
    memcpy(s_mwd_tramp, k_exp, 10);
    s_mwd_tramp[10] = 0xE9;
    int32_t back_rel = (int32_t)((va + 10u) - ((uintptr_t)s_mwd_tramp + 15u));
    memcpy(s_mwd_tramp + 11, &back_rel, 4);
    DWORD old_p = 0;
    VirtualProtect(s_mwd_tramp, 32, PAGE_EXECUTE_READ, &old_p);
    FlushInstructionCache(GetCurrentProcess(), s_mwd_tramp, 16);

    bw_patch_verified_jmp(va, k_exp, 10, (void*)hook_MRLoadResource);
    BwCore_Log("[Mods-MWD] Hooked MRLoadResource (0x0048a310) for BEASTRES.MWD overrides.\n");
}
