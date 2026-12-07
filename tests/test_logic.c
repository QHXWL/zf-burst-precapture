/* Host unit test of the decision & state-machine logic in src/module.c (no camera, no emulator).
 *
 *   cc -std=c11 -Wall -Wextra -I src -I /path/to/Fenestra/include -o test_logic tests/test_logic.c && ./test_logic
 *
 * Checks:
 *  1. H+ vs C15/C30 release-mode detection and RawAdBits (never 0 in C15/C30!).
 *  2. Natural alignment of every machine read/write and non-overlap with zf-topscreen / Fenestra core / sibling caves.
 *  3. Pre-capture & post-release frame counts across 15/20/25/30 fps and 0.1..1.0 s, d3 bucket mapping, and .data words.
 *  4. Backward-compatible and full v0.4 zfbs.sel parsing, formatting, and legacy zfbsNNNN.sel migration.
 *  5. Exhaustive Fenestra UI checks: <= 8 options/choice, <= 27 chars, and CJK-safe glyphs across every control and status branch.
 *  6. Full simulated Fenestra IPC run: preflight, foreign-word guard, cave upload, arming order, busy-guard holdoff,
 *     explicit "Off (stock)" full hook/pointer/dword/d3 restore, and FX_EVENT_STOP restore.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "module.c"

static int fails, checks;
static void ok(int c, const char *what) {
    ++checks;
    if (!c) { ++fails; printf("FAIL %s\n", what); }
}

static uint32_t want(uint32_t a, uint32_t b, uint32_t o, uint32_t st) {
    nvram_ok = 1u; nvram_masked = 1u;
    rel_a = a; rel_b = b; on = o; stopping = st;
    const uint32_t w = want_bits();
    stopping = 0u;
    return w;
}
static void parse(const char *t) { sel_parse((const uint8_t *)t, (uint32_t)strlen(t)); }
static int drawable(const char *s) {          /* the Chinese, Japanese and Korean fonts lack these */
    static const char bad[] = "$&'<=?@\\^_`jq{|}~";
    if (strlen(s) > 27u) return 0;
    for (; *s; ++s) if (strchr(bad, *s) || (unsigned char)*s >= 0x80u) return 0;
    return 1;
}

static int ranges_disjoint(uint64_t a0, uint64_t a_len, uint64_t b0, uint64_t b_len) {
    return a0 + a_len <= b0 || b0 + b_len <= a0;
}

/* ---- Simulated Fenestra service harness for fenestra_module_entry() */
enum {
    H_MACH = 1, H_TRANS = 2, H_FILES = 3, H_MEM = 4,
    H_GET = 5, H_SET = 6, H_RM = 7, H_CA = 8, H_CB = 9,
    H_BUF_PATH = 10, H_BUF_STATE = 11, H_FILE = 20
};

#define SIM_STATE_VA UINT64_C(0x0a17100000)
#define SIM_PATH_VA  UINT64_C(0x0a170ff000)

struct sim_word { uint64_t pa; uint64_t val; uint32_t size; int used; };
static struct sim_word sim_mem[256];
static uint8_t sim_cave_a[0x3000];
static uint8_t sim_cave_b[0x3000];
static uint8_t sim_state[ZFB_STATE_BYTES];
static uint8_t sim_path[PATH_BYTES];
static char sim_saved_sel[128];
static uint32_t sim_have_sel;
static uint32_t sim_ds_bits = 1u, sim_ds_d3 = 1u, sim_ds_post = 2u, sim_nvram_ds_bits = 1u;
static uint32_t sim_bits_zero_in_hsfc;
static FxUiControl sim_controls[UI_LAST + 1u];
static FxUiEvent sim_next_ev;
static int sim_has_ev;
static uint32_t sim_clean_count, sim_isync_count, sim_cave_uploads;
static FxServiceExchange sim_ex;

/* Fault-injection controls for targeted failure tests */
static uint64_t sim_fail_read_va, sim_fail_write_pa;
static uint32_t sim_fail_read_cnt, sim_fail_write_cnt;
static uint32_t sim_fail_ds_get_id, sim_fail_ds_get_cnt;
static uint32_t sim_fail_ds_set_id, sim_fail_ds_set_cnt;
static uint32_t sim_fail_file_write_cnt, sim_fail_open_files, sim_fail_open_mem, sim_busy_once;

static uint64_t sim_va_to_pa(uint64_t va) {
    if (va >= UINT64_C(0x40c00000) && va < UINT64_C(0x41600000))
        return UINT64_C(0x0a16600000) + (va - UINT64_C(0x40c00000));
    if (va >= UINT64_C(0x40200000) && va < UINT64_C(0x40c00000))
        return UINT64_C(0x0a15c00000) + (va - UINT64_C(0x40200000));
    if (va >= DRAM_MIN && va < DRAM_MAX)
        return va;
    return 0u;
}

static void sim_write_pa(uint64_t pa, uint64_t val, uint32_t bytes) {
    const uint64_t ca0 = sim_va_to_pa(ZFB_CAVE_A_VA);
    const uint64_t cb0 = sim_va_to_pa(ZFB_CAVE_B_VA);
    if (pa >= ca0 && pa + bytes <= ca0 + sizeof(sim_cave_a)) {
        memcpy(sim_cave_a + (pa - ca0), &val, bytes);
        return;
    }
    if (pa >= cb0 && pa + bytes <= cb0 + sizeof(sim_cave_b)) {
        memcpy(sim_cave_b + (pa - cb0), &val, bytes);
        return;
    }
    if (pa >= SIM_STATE_VA && pa + bytes <= SIM_STATE_VA + sizeof(sim_state)) {
        memcpy(sim_state + (pa - SIM_STATE_VA), &val, bytes);
        return;
    }
    if (pa >= SIM_PATH_VA && pa + bytes <= SIM_PATH_VA + sizeof(sim_path)) {
        memcpy(sim_path + (pa - SIM_PATH_VA), &val, bytes);
        return;
    }
    for (unsigned i = 0; i < 256u; ++i) {
        if (sim_mem[i].used && sim_mem[i].pa == pa) {
            sim_mem[i].val = val;
            sim_mem[i].size = bytes;
            return;
        }
    }
    for (unsigned i = 0; i < 256u; ++i) {
        if (!sim_mem[i].used) {
            sim_mem[i].used = 1;
            sim_mem[i].pa = pa;
            sim_mem[i].val = val;
            sim_mem[i].size = bytes;
            return;
        }
    }
}

static uint64_t sim_read_pa(uint64_t pa, uint32_t bytes) {
    const uint64_t ca0 = sim_va_to_pa(ZFB_CAVE_A_VA);
    const uint64_t cb0 = sim_va_to_pa(ZFB_CAVE_B_VA);
    uint64_t v = 0u;
    if (pa >= ca0 && pa + bytes <= ca0 + sizeof(sim_cave_a)) {
        memcpy(&v, sim_cave_a + (pa - ca0), bytes);
        return v;
    }
    if (pa >= cb0 && pa + bytes <= cb0 + sizeof(sim_cave_b)) {
        memcpy(&v, sim_cave_b + (pa - cb0), bytes);
        return v;
    }
    if (pa >= SIM_STATE_VA && pa + bytes <= SIM_STATE_VA + sizeof(sim_state)) {
        memcpy(&v, sim_state + (pa - SIM_STATE_VA), bytes);
        return v;
    }
    for (unsigned i = 0; i < 256u; ++i) {
        if (sim_mem[i].used && sim_mem[i].pa == pa) return sim_mem[i].val;
    }
    return 0u;
}

static void sim_reset_module_globals(void) {
    memset(&client, 0, sizeof(client));
    memset(&sim_ex, 0, sizeof(sim_ex));
    stage = 0u; stopping = 0u; stop_timed_out = 0u; pre_i = 0u; ui_caps = 0u; ui_i = 0u; idle = 0u;
    refresh_ui = 0u; save_pending = 0u; save_tries = 0u; save_ok = 0u;
    get_h = set_h = mach_h = trans_h = files_h = file_h = page_pa = 0u;
    mem_h = path_buf = path_addr = rm_h = 0u;
    state_buf = state_addr = ca_h = cb_h = ca_pa = cb_pa = probe_pa = 0u;
    on = 1u; sp = 0u; hm = 0u; c15 = 0u; c30 = 0u; rc = 0u; pm = 0u; pt = 5u; pr = 0u;
    orig_d3 = 9u; orig_post = 9u;
    rel_a = 0xffffffffu; rel_b = 0xffffffffu; photo_movie = 0u; bits = 0xffffffffu; set_count = 0u;
    last_want_bits = 0xffffffffu; err_fatal = 0u; poll_read_err = 0u;
    info_rd[0] = 3u; info_rd[1] = 0u; info_rd[2] = 0u; info_rd[3] = 0u;
    stat_nef = stat_fail = shown_nef = shown_fail = 0u;
    stat_err = shown_err = 0;
    memset(cur, 0, sizeof(cur));
    tab_ok = row = pre_ok = hsfc_ok = caves_ready = reuse_state = have_main = leg_n = 0u;
    nvram_pa = 0u; nvram_ok = nvram_masked = nvram_cur = 0u;
    err = tab_err = hsfc_err = 0;
    selk = selphase = sel_last1 = sel_first_missing = 0u;
    idx = up_off = cfg_idx = cur_armed = d3_dirty = d3_overridden = post_overridden = 0u;
    hsfc_dirty = 1u;
    quiet_passes = busy_acc = 0u;
    last_quiet_ms = stop_deadline_ms = cave_hdr0 = 0u;
    shown_sig = 0xffffffffu;
    memset(text_pa, 0, sizeof(text_pa));
    memset(text_cur, 0, sizeof(text_cur));
    memset(ptr_pa, 0, sizeof(ptr_pa));
    memset(ptr_cur, 0, sizeof(ptr_cur));
    memset(dword_pa, 0, sizeof(dword_pa));
    memset(dword_cur, 0, sizeof(dword_cur));
}

static void sim_init_stock_fw(void) {
    memset(sim_mem, 0, sizeof(sim_mem));
    memset(sim_cave_a, 0, sizeof(sim_cave_a));
    memset(sim_cave_b, 0, sizeof(sim_cave_b));
    memset(sim_state, 0, sizeof(sim_state));
    memset(sim_path, 0, sizeof(sim_path));
    memset(sim_controls, 0, sizeof(sim_controls));
    sim_saved_sel[0] = '\0';
    sim_have_sel = 0u;
    sim_ds_bits = 1u; sim_ds_d3 = 1u; sim_ds_post = 2u; sim_nvram_ds_bits = 1u;
    sim_bits_zero_in_hsfc = 0u;
    sim_has_ev = 0;
    sim_clean_count = sim_isync_count = sim_cave_uploads = 0u;
    sim_fail_read_va = sim_fail_write_pa = 0u;
    sim_fail_read_cnt = sim_fail_write_cnt = 0u;
    sim_fail_ds_get_id = sim_fail_ds_get_cnt = 0u;
    sim_fail_ds_set_id = sim_fail_ds_set_cnt = 0u;
    sim_fail_file_write_cnt = sim_fail_open_files = sim_fail_open_mem = sim_busy_once = 0u;

    for (unsigned i = 0; i < NPRE; ++i)
        sim_write_pa(sim_va_to_pa(k_pre_va[i]), k_pre_val[i], 4u);
    sim_write_pa(sim_va_to_pa(NVRAM_INSN_VA), NVRAM_INSN_VAL, 4u);
    sim_write_pa(sim_va_to_pa(NVRAM_DSID_VA), NVRAM_DSID_VAL, 8u);
    sim_write_pa(sim_va_to_pa(NVRAM_SZ_VA), 2u, 4u);
    for (unsigned i = 0; i < NROWS; ++i)
        sim_write_pa(sim_va_to_pa(CHX_VA(i)), stock_word(i), 8u);
    for (unsigned i = 0; i < ZFB_TEXT_HOOK_COUNT; ++i)
        sim_write_pa(sim_va_to_pa(zfb_text_va[i]), zfb_text_orig[i], 4u);
    for (unsigned i = 0; i < ZFB_DATA_PTR_COUNT; ++i)
        sim_write_pa(sim_va_to_pa(zfb_ptr_va[i]), zfb_ptr_orig[i], 8u);
    for (unsigned i = 0; i < ZFB_DATA_WORD_COUNT; ++i)
        sim_write_pa(sim_va_to_pa(zfb_dword_va[i]), zfb_dword_orig[i], 4u);

    /* Default camera state: C15 (rel_a=1, rel_b=6, photo=0), RAW+Fine (qual=0), L, FX, SDR */
    sim_write_pa(REL_A_VA, 1u, 8u);
    sim_write_pa(REL_B_VA, (uint64_t)6u << 32, 8u);
    sim_write_pa(ZF_PHOTO_MOVIE, 0u, 4u);
    sim_write_pa(ZF_DS_QUALITY, 0u, 4u);
    sim_write_pa(ZF_DS_SIZE, 0u, 4u);
    sim_write_pa(ZF_DS_AREA, 0u, 4u);
    sim_write_pa(ZF_DS_TONE, 0u, 4u);
    for (unsigned i = 0; i < NBUSY; ++i)
        sim_write_pa(k_busy_va[i], 0u, k_busy_bytes[i]);
}

static void sim_service_req(const FxServiceRequest *q, FxServiceReply *r) {
    memset(r, 0, sizeof(*r));
    r->sequence = q->sequence;
    if (sim_busy_once) { sim_busy_once = 0u; r->result = FX_BUSY; return; }
    r->result = FX_OK;

    if (q->operation == FX_S_UI) {
        const uint64_t uop = q->arg[0];
        if (uop == FX_UI_QUERY) {
            FxUiInfo info = { .abi = 1u, .bytes = sizeof(info), .capabilities = FX_UI_CAP_ROOT,
                              .controls = 16u, .events = 16u, .options = 8u, .text_bytes = FX_UI_TEXT };
            r->bytes = sizeof(info);
            memcpy(r->data, &info, sizeof(info));
        } else if (uop == FX_UI_PUT) {
            FxUiControl c;
            memcpy(&c, q->data, sizeof(c));
            if (c.id <= UI_LAST) sim_controls[c.id] = c;
        } else if (uop == FX_UI_POLL) {
            if (sim_has_ev) {
                r->bytes = sizeof(sim_next_ev);
                memcpy(r->data, &sim_next_ev, sizeof(sim_next_ev));
                sim_has_ev = 0;
            }
        }
        return;
    }

    if (q->operation != FX_S_PLATFORM) { r->result = FX_ARGUMENT; return; }
    const uint64_t pop = q->arg[0], h = q->arg[1], sub = q->arg[2], len = q->arg[3];

    if (pop == FX_BIND_DECLARE) return;
    if (pop == FX_BIND_OPEN) {
        const char *nm = (const char *)q->data;
        if (strcmp(nm, "core.machine") == 0) r->value[0] = H_MACH;
        else if (strcmp(nm, "core.translation") == 0) r->value[0] = H_TRANS;
        else if (strcmp(nm, "card.files") == 0) { if (sim_fail_open_files) r->result = FX_ARGUMENT; else r->value[0] = H_FILES; }
        else if (strcmp(nm, "core.memory") == 0) { if (sim_fail_open_mem) r->result = FX_ARGUMENT; else r->value[0] = H_MEM; }
        else if (strcmp(nm, "zf.burst.dsget") == 0) r->value[0] = H_GET;
        else if (strcmp(nm, "zf.burst.dsset") == 0) r->value[0] = H_SET;
        else if (strcmp(nm, "zf.burst.rm") == 0) r->value[0] = H_RM;
        else if (strcmp(nm, "zf.c301.burst.cavea") == 0) r->value[0] = H_CA;
        else if (strcmp(nm, "zf.c301.burst.caveb") == 0) r->value[0] = H_CB;
        else r->result = FX_ARGUMENT;
        return;
    }
    if (pop == FX_BIND_STORE) {
        if (h == H_CA && sub + len <= sizeof(sim_cave_a)) { memcpy(sim_cave_a + sub, q->data, (size_t)len); ++sim_cave_uploads; }
        else if (h == H_CB && sub + len <= sizeof(sim_cave_b)) { memcpy(sim_cave_b + sub, q->data, (size_t)len); ++sim_cave_uploads; }
        else r->result = FX_ARGUMENT;
        return;
    }
    if (pop != FX_BIND_CALL) { r->result = FX_ARGUMENT; return; }

    if (h == H_MACH) {
        FxMachineRequest mr;
        memcpy(&mr, q->data, sizeof(mr));
        const uint64_t pa = sim_va_to_pa(mr.address);
        if (!pa) { r->result = FX_ARGUMENT; return; }
        if (sub == FX_MACHINE_READ) {
            if (sim_fail_read_cnt && mr.address == sim_fail_read_va) { --sim_fail_read_cnt; r->result = FX_ARGUMENT; return; }
            r->value[0] = sim_read_pa(pa, mr.bytes);
        } else if (sub == FX_MACHINE_WRITE) {
            if (sim_fail_write_cnt && pa == sim_fail_write_pa) { --sim_fail_write_cnt; r->result = FX_ARGUMENT; return; }
            sim_write_pa(pa, mr.value, mr.bytes);
        }
        else if (sub == FX_MACHINE_CLEAN) ++sim_clean_count;
        else if (sub == FX_MACHINE_INSTRUCTIONS) ++sim_isync_count;
        return;
    }
    if (h == H_TRANS) {
        uint64_t targs[8];
        memcpy(targs, q->data, sizeof(targs));
        const uint64_t pa = sim_va_to_pa(targs[0]);
        if (!pa) { r->value[0] = 1u; return; }
        /* Emulate RX .text VA being read-only via VA, writable via PA */
        if (targs[1] == FX_TRANSLATE_EL1_WRITE && targs[0] < DRAM_MIN) { r->value[0] = 1u; return; }
        r->value[0] = (pa & PA_MASK);
        return;
    }
    if (h == H_MEM) {
        if (sub == FX_MEMORY_ALLOCATE) {
            FxMemoryRequest mr;
            memcpy(&mr, q->data, sizeof(mr));
            if (mr.bytes == PATH_BYTES) { r->value[0] = H_BUF_PATH; r->value[1] = SIM_PATH_VA; }
            else if (mr.bytes == ZFB_STATE_BYTES) { r->value[0] = H_BUF_STATE; r->value[1] = SIM_STATE_VA; }
            else r->result = FX_BUDGET;
        } else if (sub == FX_MEMORY_WRITE) {
            FxMemoryRequest mr;
            memcpy(&mr, q->data, sizeof(mr));
            if (mr.handle == H_BUF_PATH && mr.offset + mr.bytes <= sizeof(sim_path))
                memcpy(sim_path + mr.offset, q->data + sizeof(mr), mr.bytes);
            else r->result = FX_ARGUMENT;
        } else if (sub == FX_MEMORY_FROM_MODULE) {
            FxModuleMemoryRequest mm;
            memcpy(&mm, q->data, sizeof(mm));
            if (mm.handle == H_BUF_STATE && mm.offset + mm.bytes <= sizeof(sim_state))
                memcpy(sim_state + mm.offset, (const void *)(uintptr_t)mm.module_address, mm.bytes);
            else r->result = FX_ARGUMENT;
        }
        return;
    }
    if (h == H_FILES) {
        FxFileRequest fr;
        memcpy(&fr, q->data, sizeof(fr));
        if (sub == FX_FILE_OPEN) {
            if (fr.mode == FX_FILE_READ_ONLY) {
                if (strcmp(fr.name, SEL_FILE) == 0 && sim_have_sel) r->value[0] = H_FILE;
                else r->result = FX_EMPTY;
            } else {
                sim_have_sel = 1u;
                r->value[0] = H_FILE;
            }
        } else if (sub == FX_FILE_READ) {
            const uint32_t n = (uint32_t)strlen(sim_saved_sel);
            r->bytes = n;
            memcpy(r->data, sim_saved_sel, n);
        } else if (sub == FX_FILE_WRITE) {
            if (sim_fail_file_write_cnt) { --sim_fail_file_write_cnt; r->result = FX_ARGUMENT; return; }
            const uint32_t n = fr.bytes < sizeof(sim_saved_sel) - 1u ? fr.bytes : (uint32_t)sizeof(sim_saved_sel) - 1u;
            memcpy(sim_saved_sel, q->data + sizeof(fr), n);
            sim_saved_sel[n] = '\0';
        }
        return;
    }
    if (h == H_GET || h == H_SET || h == H_RM) {
        uint64_t ca[8];
        memcpy(ca, q->data, sizeof(ca));
        if (h == H_GET) {
            if (sim_fail_ds_get_cnt && (uint32_t)ca[0] == sim_fail_ds_get_id) { --sim_fail_ds_get_cnt; r->result = FX_ARGUMENT; return; }
            if (ca[0] == DS_RAW_AD_BITS) r->value[0] = sim_ds_bits;
            else if (ca[0] == DS_PRE_BURST) r->value[0] = sim_ds_d3;
            else if (ca[0] == DS_POST_BURST) r->value[0] = sim_ds_post;
        } else if (h == H_SET) {
            if (sim_fail_ds_set_cnt && (uint32_t)ca[0] == sim_fail_ds_set_id) { --sim_fail_ds_set_cnt; r->result = FX_ARGUMENT; return; }
            if (ca[0] == DS_RAW_AD_BITS) {
                sim_ds_bits = (uint32_t)ca[1];
                if (sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) != 0u)
                    sim_nvram_ds_bits = sim_ds_bits;
                const uint64_t rb = sim_read_pa(REL_B_VA, 8u) >> 32;
                if (sim_ds_bits == 0u && (rb == 3u || rb == 6u)) sim_bits_zero_in_hsfc = 1u;
            } else if (ca[0] == DS_PRE_BURST) sim_ds_d3 = (uint32_t)ca[1];
            else if (ca[0] == DS_POST_BURST) sim_ds_post = (uint32_t)ca[1];
        } else if (h == H_RM) {
            sim_have_sel = 0u;
        }
    }
}

static void sim_run_until_idle(uint64_t *now_ms, uint32_t ev_kind, uint32_t max_steps) {
    FxServiceModule api;
    memset(&api, 0, sizeof(api));
    api.base.bytes = sizeof(api);
    api.service_abi = FX_SERVICE_ABI;
    api.owner = 1u;
    api.generation = 1u;
    api.capabilities = FX_SDK_CAPS;
    api.exchange = &sim_ex;
    api.event = ev_kind;

    for (uint32_t step = 0u; step < max_steps; ++step) {
        if (client.pending && sim_ex.reply.sequence != client.pending) {
            sim_service_req(&sim_ex.request, &sim_ex.reply);
        }
        api.time_ms = *now_ms;
        (void)fenestra_module_entry(&api.base);
        api.event = FX_EVENT_TICK;
        if (stage == ST_DONE || !client.pending) break;
        const int is_ui_poll = (sim_ex.request.operation == FX_S_UI && sim_ex.request.arg[0] == FX_UI_POLL);
        if (is_ui_poll && !sim_has_ev && !save_pending && !refresh_ui && !hsfc_dirty && leg_n == 0u) {
            /* Module is parked in ST_IDLE waiting for next UI event; leave FX_UI_POLL pending */
            break;
        }
        sim_service_req(&sim_ex.request, &sim_ex.reply);
        *now_ms += 1u;
    }
}

static void sim_run_one_pass(uint64_t *now_ms, uint32_t ev_kind, uint32_t max_steps) {
    FxServiceModule api;
    memset(&api, 0, sizeof(api));
    api.base.bytes = sizeof(api);
    api.service_abi = FX_SERVICE_ABI;
    api.owner = 1u;
    api.generation = 1u;
    api.capabilities = FX_SDK_CAPS;
    api.exchange = &sim_ex;
    api.event = ev_kind;

    int left_idle = 0;
    for (uint32_t step = 0u; step < max_steps; ++step) {
        if (client.pending && sim_ex.reply.sequence != client.pending) {
            sim_service_req(&sim_ex.request, &sim_ex.reply);
        }
        api.time_ms = *now_ms;
        (void)fenestra_module_entry(&api.base);
        api.event = FX_EVENT_TICK;
        if (stage != ST_IDLE) left_idle = 1;
        if (stage == ST_DONE || !client.pending) break;
        const int is_ui_poll = (sim_ex.request.operation == FX_S_UI && sim_ex.request.arg[0] == FX_UI_POLL);
        if (left_idle && is_ui_poll && !sim_has_ev && !save_pending && !refresh_ui) break;
        sim_service_req(&sim_ex.request, &sim_ex.reply);
        *now_ms += 1u;
    }
}

static int sim_run_until_stage(uint64_t *now_ms, uint32_t ev_kind, uint32_t target_stage, uint32_t max_steps) {
    FxServiceModule api;
    memset(&api, 0, sizeof(api));
    api.base.bytes = sizeof(api);
    api.service_abi = FX_SERVICE_ABI;
    api.owner = 1u;
    api.generation = 1u;
    api.capabilities = FX_SDK_CAPS;
    api.exchange = &sim_ex;
    api.event = ev_kind;

    for (uint32_t step = 0u; step < max_steps; ++step) {
        if (client.pending && sim_ex.reply.sequence != client.pending) {
            sim_service_req(&sim_ex.request, &sim_ex.reply);
        }
        api.time_ms = *now_ms;
        (void)fenestra_module_entry(&api.base);
        api.event = FX_EVENT_TICK;
        if (stage == target_stage && client.pending) return 1;
        if (stage == ST_DONE || !client.pending) break;
        sim_service_req(&sim_ex.request, &sim_ex.reply);
        *now_ms += 1u;
    }
    return stage == target_stage;
}

static void sim_run_to_stop_done(uint64_t *now_ms, uint32_t max_steps) {
    FxServiceModule api;
    memset(&api, 0, sizeof(api));
    api.base.bytes = sizeof(api);
    api.service_abi = FX_SERVICE_ABI;
    api.owner = 1u;
    api.generation = 1u;
    api.capabilities = FX_SDK_CAPS;
    api.exchange = &sim_ex;
    api.event = FX_EVENT_STOP;

    for (uint32_t step = 0u; step < max_steps; ++step) {
        if (client.pending && sim_ex.reply.sequence != client.pending) {
            sim_service_req(&sim_ex.request, &sim_ex.reply);
        }
        api.time_ms = *now_ms;
        (void)fenestra_module_entry(&api.base);
        api.event = FX_EVENT_TICK;
        if (stage == ST_DONE) break;
        if (client.pending) sim_service_req(&sim_ex.request, &sim_ex.reply);
        *now_ms += 10u;
    }
}

static int sim_all_hooks_equal_orig(void) {
    for (unsigned i = 0; i < ZFB_TEXT_HOOK_COUNT; ++i)
        if ((uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[i]), 4u) != zfb_text_orig[i]) return 0;
    for (unsigned i = 0; i < ZFB_DATA_PTR_COUNT; ++i)
        if (sim_read_pa(sim_va_to_pa(zfb_ptr_va[i]), 8u) != zfb_ptr_orig[i]) return 0;
    for (unsigned i = 0; i < ZFB_DATA_WORD_COUNT; ++i)
        if ((uint32_t)sim_read_pa(sim_va_to_pa(zfb_dword_va[i]), 4u) != zfb_dword_orig[i]) return 0;
    return 1;
}

static int sim_all_hooks_installed(void) {
    for (unsigned i = 0; i < ZFB_TEXT_HOOK_COUNT; ++i)
        if ((uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[i]), 4u) != zfb_text_new[i]) return 0;
    for (unsigned i = 0; i < ZFB_DATA_PTR_COUNT; ++i)
        if (sim_read_pa(sim_va_to_pa(zfb_ptr_va[i]), 8u) != zfb_ptr_new[i]) return 0;
    for (unsigned i = 0; i < ZFB_DATA_WORD_COUNT; ++i)
        if ((uint32_t)sim_read_pa(sim_va_to_pa(zfb_dword_va[i]), 4u) != want_dword(i)) return 0;
    return 1;
}

int main(void) {
    /* 1. H+ = continuous (key 0x2000 = 1) and extended (key 0x1F26 = 2); NEVER 0 in C15/C30 */
    ok(want(1, 2, 1, 0) == 0u, "H+ option on -> 12-bit (0)");
    ok(want(1, 2, 0, 0) == 1u, "H+ option off -> 14-bit (1)");
    ok(want(1, 2, 1, 1) == 1u, "H+ while stopping -> 14-bit");
    ok(want(1, 1, 1, 0) == 1u, "CH -> 14-bit");
    ok(want(1, 0, 1, 0) == 1u, "CL -> 14-bit");
    ok(want(0, 2, 1, 0) == 1u, "S (sub 2) -> 14-bit");
    ok(want(2, 2, 1, 0) == 1u, "other mode -> 14-bit");
    ok(want(1, 3, 1, 0) == 1u, "C30 sub value -> 14-bit (never 0 in C30)");
    ok(want(1, 6, 1, 0) == 1u, "C15 sub value -> 14-bit (never 0 in C15)");
    ok(want(0xffffffffu, 0xffffffffu, 1, 0) == 1u, "unread mode -> 14-bit");

    /* 2. Alignment & coexistence checks */
    int aligned = 1;
    for (unsigned i = 0u; i < NPRE; ++i) aligned &= (k_pre_va[i] & 3u) == 0u;
    for (unsigned i = 0u; i < ZFB_TEXT_HOOK_COUNT; ++i) aligned &= (zfb_text_va[i] & 3u) == 0u;
    for (unsigned i = 0u; i < ZFB_DATA_PTR_COUNT; ++i) aligned &= (zfb_ptr_va[i] & 7u) == 0u;
    for (unsigned i = 0u; i < ZFB_DATA_WORD_COUNT; ++i) aligned &= (zfb_dword_va[i] & 3u) == 0u;
    for (unsigned i = 0u; i < NBUSY; ++i) aligned &= (k_busy_va[i] & (k_busy_bytes[i] - 1u)) == 0u;
    for (unsigned i = 0u; i < NINFO; ++i) aligned &= (k_info_va[i] & 3u) == 0u;
    ok(aligned, "all machine read/write VAs naturally aligned");
    ok((REL_A_VA & 7u) == 0u && (REL_B_VA & 7u) == 0u, "release-mode reads 8-byte aligned");
    ok(REL_B_VA + 4u == UINT64_C(0x0a03cd9194), "continuous-mode word is high half of second read");

    ok(ZFB_CAVE_A_BYTES <= 0x3000u && ZFB_CAVE_B_BYTES <= 0x3000u, "Cave A and Cave B fit 12 KiB windows");
    ok(ranges_disjoint(ZFB_CAVE_A_VA, 0x3000u, UINT64_C(0x4127e000), 0x1000u) &&
       ranges_disjoint(ZFB_CAVE_B_VA, 0x3000u, UINT64_C(0x4127e000), 0x1000u), "disjoint from zf-topscreen cave 0x4127E000");
    ok(ranges_disjoint(ZFB_CAVE_A_VA, 0x3000u, ZFB_CAVE_B_VA, 0x3000u), "Cave A and Cave B are disjoint");
    int hook_no_clash = 1;
    static const uint64_t forbidden_hooks[] = {
        UINT64_C(0x40fe1698), UINT64_C(0x408851e8), /* zf-topscreen */
        UINT64_C(0x40338ee8), UINT64_C(0x403b8024), UINT64_C(0x403e42b4) /* Fenestra link81 menu hooks */
    };
    for (unsigned i = 0; i < ZFB_TEXT_HOOK_COUNT; ++i)
        for (unsigned j = 0; j < sizeof(forbidden_hooks) / sizeof(forbidden_hooks[0]); ++j)
            if (zfb_text_va[i] == forbidden_hooks[j]) hook_no_clash = 0;
    ok(hook_no_clash, "zero overlap with zf-topscreen or Fenestra core hooks");

    /* 3. Frame counts, FPS math, d3 bucket & .data scalar words */
    ok(pre_frames_for(15u, 3u) == 5u && pre_frames_for(15u, 5u) == 8u && pre_frames_for(15u, 10u) == 15u, "stock C15 pre-cap counts 5/8/15");
    ok(pre_frames_for(30u, 3u) == 9u && pre_frames_for(30u, 5u) == 15u && pre_frames_for(30u, 10u) == 30u, "stock C30 pre-cap counts 9/15/30");
    static const uint32_t exp_c20[10] = { 2u, 4u, 6u, 8u, 10u, 12u, 14u, 16u, 18u, 20u };
    static const uint32_t exp_c25[10] = { 3u, 5u, 8u, 10u, 13u, 15u, 18u, 20u, 23u, 25u };
    int c20_ok = 1, c25_ok = 1;
    for (uint32_t t = 1u; t <= 10u; ++t) {
        if (pre_frames_for(20u, t) != exp_c20[t - 1u]) c20_ok = 0;
        if (pre_frames_for(25u, t) != exp_c25[t - 1u]) c25_ok = 0;
    }
    ok(c20_ok && c25_ok && pre_frames_for(20u, 0u) == 0u && pre_frames_for(20u, 11u) == 0u, "C20 & C25 0.1..1.0 s frame counts");
    ok(post_frames_for(20u, 0u) == 20u && post_frames_for(25u, 2u) == 75u && post_frames_for(30u, 3u) == 0x7fffffffu, "post-release frame counts");
    ok(d3_step_for(0u) == 0u && d3_step_for(1u) == 1u && d3_step_for(3u) == 1u &&
       d3_step_for(4u) == 2u && d3_step_for(5u) == 2u && d3_step_for(6u) == 3u && d3_step_for(10u) == 3u, "d3 bucket mapping");

    hm = 1u; c15 = 1u; c30 = 1u; stopping = 0u; /* C15=20, C30=25 */
    ok(want_dword(0) == 30u && want_dword(1) == 0x7022u && want_dword(2) == 0x7023u &&
       want_dword(5) == 0x70237022u, "want_dword for C20 + C25");
    for (unsigned i = 0; i < ZFB_DATA_WORD_COUNT; ++i)
        ok(dword_accept(i, want_dword(i)) && dword_accept(i, zfb_dword_orig[i]), "dword_accept accepts stock & module values");
    ok(!dword_accept(0, 99u) && !dword_accept(5, 0x12345678u), "dword_accept rejects foreign values");
    hm = 0u; c15 = 0u; c30 = 0u;

    /* 4. Save file parser, formatter & backward compatibility */
    char n[16];
    sel_name(n, 0u); ok(strcmp(n, "zfbs0000.sel") == 0, "sel name 0");
    sel_name(n, 0x00abu); ok(strcmp(n, "zfbs00ab.sel") == 0, "sel name 0xab");
    sim_reset_module_globals();
    parse("zf-burst h=0 s=2\n");
    ok(on == 0u && sp == 2u && hm == 0u && pt == 5u, "v0.3 zfbs.sel backward-compatible");
    sim_reset_module_globals();
    parse("zf-burst m=1 e=0\n");
    ok(on == 1u && hm == 0u, "legacy v0.1 m=1 e=0 file ignores m=1");
    parse("zf-burst h=1 s=3\n"); ok(sp == 3u, "s=3 -> 17 fps (58 ms)");
    parse("zf-burst h=1 s=6\n"); ok(sp == 3u, "s=6 from test build -> clamped to 17 fps");
    parse("zf-burst h=0 s=1 m=2 c=2 k=1 b=6 p=2 t=10 r=4 d=2 o=1\n");
    ok(on == 0u && sp == 1u && hm == 1u && c15 == 2u && c30 == 1u && rc == 6u &&
       pm == 2u && pt == 10u && pr == 4u && orig_d3 == 2u && orig_post == 1u, "full v0.4 multi-digit parse (t=10, legacy m=2 -> 1)");
    ok(cfg_word(5u) == (ZFB_F_RAWMOD | ZFB_F_GRADE), "C15+C30 mod On enables RAW+JPEG + speed + precap together");
    parse("zf-burst m=9 c=9 k=9 b=9 p=9 t=0 t=11 r=9 d=5 o=8\n");
    ok(hm == 1u && c15 == 2u && c30 == 1u && rc == 6u && pm == 2u && pt == 10u &&
       pr == 4u && orig_d3 == 2u && orig_post == 1u, "out-of-range keys ignored");
    {
        char buf[SEL_BUF_CAP];
        const uint32_t len = sel_format(buf, sizeof(buf));
        ok(len < sizeof(buf), "sel_format fits SEL_BUF_CAP");
        sim_reset_module_globals();
        parse(buf);
        ok(on == 0u && sp == 1u && hm == 1u && c15 == 2u && c30 == 1u && rc == 6u &&
           pm == 2u && pt == 10u && pr == 4u && orig_d3 == 2u && orig_post == 1u, "sel_format -> sel_parse round-trip");
    }

    /* H+ interval table checks */
    sim_reset_module_globals();
    sp = 0u; ok(want_word(0) == w64(71u, 89u) && want_word(2) == w64(66u, 120u), "speed 14: stock words");
    sp = 1u; ok(want_word(0) == w64(66u, 89u) && want_word(1) == w64(66u, 89u) && want_word(2) == w64(66u, 120u), "speed 15: 12-bit 66 ms");
    sp = 2u; ok(want_word(0) == w64(62u, 89u) && want_word(1) == w64(62u, 89u) && want_word(2) == w64(62u, 120u), "speed 16: 12-bit 62 ms");
    sp = 3u; ok(want_word(0) == w64(58u, 89u) && want_word(1) == w64(58u, 89u) && want_word(2) == w64(58u, 120u), "speed 17: 12-bit 58 ms");
    ok(word_ok(0, w64(71u, 89u)) && word_ok(0, w64(66u, 89u)) && word_ok(0, w64(62u, 89u)) &&
       word_ok(0, w64(58u, 89u)) && word_ok(0, w64(50u, 89u)), "accepted H+ words");
    ok(!word_ok(0, w64(71u, 71u)) && !word_ok(0, w64(49u, 89u)) && !word_ok(2, w64(66u, 89u)), "foreign H+ words rejected");

    /* 5. Exhaustive UI control & status string checks (<=8 options, <=27 chars, CJK-safe) */
    {
        char s[64];
        int all_draw = 1;
        hm = 1u; hsfc_ok = 1u; cur_armed = 1u; rel_a = 1u; rel_b = 6u;
        info_rd[0] = 0u; info_rd[1] = 0u; info_rd[2] = 0u; info_rd[3] = 1u;
        status_text(s, sizeof(s));
        ok(strcmp(s, "HLG: RAW off, HEIF only") == 0 && drawable(s), "HLG refusal status text");

        info_rd[3] = 0u; info_rd[2] = 4u;
        status_text(s, sizeof(s));
        ok(strcmp(s, "16:9/1:1 off in C15/C30") == 0 && drawable(s), "16:9/1:1 notice status text");

        info_rd[2] = 0u; info_rd[1] = 1u;
        status_text(s, sizeof(s));
        ok(strcmp(s, "C15/C30: JPG/HEIF is L") == 0 && drawable(s), "M/S -> L notice status text");

        info_rd[1] = 0u; info_rd[0] = 1u; c15 = 1u; pm = 2u; pt = 5u;
        status_text(s, sizeof(s));
        ok(strcmp(s, "C20 RAW 10f live") == 0 && drawable(s), "C20 RAW 10f live status text");

        for (uint32_t m_v = 0u; m_v <= 1u; ++m_v)
        for (uint32_t c_v = 0u; c_v <= 2u; ++c_v)
        for (uint32_t k_v = 0u; k_v <= 2u; ++k_v)
        for (uint32_t p_v = 0u; p_v <= 2u; ++p_v)
        for (uint32_t t_v = 1u; t_v <= 10u; ++t_v)
        for (uint32_t r_v = 0u; r_v <= 4u; ++r_v) {
            hm = m_v; c15 = c_v; c30 = k_v; pm = p_v; pt = t_v; pr = r_v;
            precap_step_text(s, sizeof(s)); if (!drawable(s)) all_draw = 0;
            post_step_text(s, sizeof(s));   if (!drawable(s)) all_draw = 0;
            for (uint32_t rb = 1u; rb <= 6u; ++rb)
            for (uint32_t q_v = 0u; q_v <= 3u; ++q_v) {
                rel_a = 1u; rel_b = rb; info_rd[0] = q_v; info_rd[1] = 0u; info_rd[2] = 0u; info_rd[3] = 0u;
                status_text(s, sizeof(s)); if (!drawable(s)) all_draw = 0;
            }
        }
        ok(all_draw, "all dynamic precap/post/status combinations <=27 chars & CJK-safe");

        /* Counter status formatting (<= 27 chars, CJK-safe) */
        format_counter_status(s, sizeof(s), 42u, 0u, 0);
        ok(strcmp(s, "Live: 42 NEF, 0 err") == 0 && drawable(s), "counter status: Live: 42 NEF, 0 err");
        format_counter_status(s, sizeof(s), 0u, 12u, -24);
        ok(strcmp(s, "Err -24: 0 NEF, 12 fail") == 0 && drawable(s), "counter status: Err -24: 0 NEF, 12 fail");
        format_counter_status(s, sizeof(s), 9999999u, 0u, 0);
        ok(drawable(s), "counter status: huge n_nef clamped & CJK-safe");
        format_counter_status(s, sizeof(s), 99999u, 99999u, -2147483647 - 1);
        ok(drawable(s), "counter status: INT32_MIN & huge fail clamped <= 27 & CJK-safe");
        format_counter_status(s, sizeof(s), 123u, 45u, 0x04350080);
        ok(drawable(s), "counter status: positive 32-bit err clamped <= 27 & CJK-safe");
    }

    /* 5b. two_lists & Role 0..3 per-card dispatch (RAW+JPEG and RAW-only) */
    {
        const uint32_t jid_s0 = (0u << 29) | 0x100u; /* slot 0, type 0 (JPEG) */
        const uint32_t jid_s1 = (1u << 29) | 0x100u; /* slot 1, type 0 (JPEG) */
        ok(zfb_two_lists_vals(1u, 0u, 2u, 1u, 1u, 0u, jid_s0, jid_s1) == 1, "two_lists: role=1 pri=0 valid");
        ok(zfb_two_lists_vals(2u, 1u, 2u, 1u, 1u, 0u, jid_s1, jid_s0) == 1, "two_lists: role=2 pri=1 valid");
        ok(zfb_two_lists_vals(3u, 0u, 2u, 1u, 1u, 0u, jid_s0, jid_s1) == 1, "two_lists: role=3 pri=0 valid");
        ok(zfb_two_lists_vals(0u, 0u, 2u, 1u, 1u, 0u, jid_s0, jid_s1) == 0, "two_lists: role=0 (Overflow) -> single");
        ok(zfb_two_lists_vals(2u, 0u, 1u, 1u, 1u, 0u, jid_s0, jid_s1) == 0, "two_lists: n_list!=2 -> single");
        ok(zfb_two_lists_vals(2u, 0u, 2u, 1u, 1u, 1u, jid_s0, jid_s1) == 0, "two_lists: sink1!=0 -> single");
        ok(zfb_two_lists_vals(2u, 0u, 2u, 1u, 1u, 0u, jid_s0 | 2u, jid_s1) == 0, "two_lists: non-JPEG id0 -> single");
        ok(zfb_two_lists_vals(2u, 0u, 2u, 1u, 1u, 0u, jid_s1, jid_s0) == 0, "two_lists: swapped slot order -> single");
        ok(zfb_two_lists_vals(2u, 2u, 2u, 1u, 1u, 0u, jid_s0, jid_s1) == 0, "two_lists: invalid pri=2 -> single");

        /* RAW+JPEG (qual=0) across Roles 0..3 */
        ok(zfb_card_action(0u, 0u, 0, 0) == ZFB_ACT_BOTH,     "RAW+JPG Role 0 (Overflow, 1 card) -> BOTH");
        ok(zfb_card_action(0u, 1u, 1, 0) == ZFB_ACT_BOTH,     "RAW+JPG Role 1 (Backup) pri -> BOTH");
        ok(zfb_card_action(0u, 1u, 1, 1) == ZFB_ACT_BOTH,     "RAW+JPG Role 1 (Backup) sec -> BOTH");
        ok(zfb_card_action(0u, 2u, 1, 0) == ZFB_ACT_NEF_ONLY, "RAW+JPG Role 2 (RAW pri + JPG sec) pri -> NEF_ONLY");
        ok(zfb_card_action(0u, 2u, 1, 1) == ZFB_ACT_JPG_ONLY, "RAW+JPG Role 2 (RAW pri + JPG sec) sec -> JPG_ONLY");
        ok(zfb_card_action(0u, 3u, 1, 0) == ZFB_ACT_BOTH,     "RAW+JPG Role 3 (JPG+JPG) pri -> BOTH");
        ok(zfb_card_action(0u, 3u, 1, 1) == ZFB_ACT_JPG_ONLY, "RAW+JPG Role 3 (JPG+JPG) sec -> JPG_ONLY");

        /* RAW-only (qual=1) across Roles 0..3 */
        ok(zfb_card_action(1u, 0u, 0, 0) == ZFB_ACT_NEF_ONLY,    "RAW-only Role 0 (Overflow) -> NEF_ONLY");
        ok(zfb_card_action(1u, 1u, 1, 0) == ZFB_ACT_NEF_ONLY,    "RAW-only Role 1 (Backup) pri -> NEF_ONLY");
        ok(zfb_card_action(1u, 1u, 1, 1) == ZFB_ACT_NEF_ONLY,    "RAW-only Role 1 (Backup) sec -> NEF_ONLY");
        ok(zfb_card_action(1u, 2u, 1, 0) == ZFB_ACT_NEF_ONLY,    "RAW-only Role 2 pri -> NEF_ONLY");
        ok(zfb_card_action(1u, 2u, 1, 1) == ZFB_ACT_CANCEL_ONLY, "RAW-only Role 2 sec -> CANCEL_ONLY");
        ok(zfb_card_action(1u, 3u, 1, 0) == ZFB_ACT_NEF_ONLY,    "RAW-only Role 3 pri -> NEF_ONLY");
        ok(zfb_card_action(1u, 3u, 1, 1) == ZFB_ACT_CANCEL_ONLY, "RAW-only Role 3 sec -> CANCEL_ONLY");
    }

    /* 6a. Simulated boot (default m=0): caves uploaded, all hooks untouched, UI controls valid */
    sim_reset_module_globals();
    sim_init_stock_fw();
    uint64_t now_ms = 1000u;
    sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
    ok(pre_ok == 1u && tab_ok == 1u && hsfc_ok == 1u && caves_ready == 1u, "sim boot: preflight & cave upload succeeded");
    ok(sim_read_pa(sim_va_to_pa(ZFB_CAVE_A_VA), 4u) == ZFB_CAVE_MAGIC, "sim boot: Cave A magic uploaded");
    ok(sim_read_pa(sim_va_to_pa(ZFB_CAVE_A_VA) + ZFB_CAVE_STATE_OFF, 8u) == SIM_STATE_VA, "sim boot: Cave A state pointer patched");
    ok(sim_read_pa(SIM_STATE_VA, 4u) == ZFB_STATE_MAGIC && sim_read_pa(SIM_STATE_VA + 4u, 4u) == 0u, "sim boot: state magic written, armed==0");
    ok(sim_all_hooks_equal_orig(), "sim boot (m=0): all 18 .text + 17 .data ptrs + 6 .data words untouched");
    ok(sim_bits_zero_in_hsfc == 0u, "sim boot: DS 0x0600040A never set to 0 in C15");

    int ui_valid = 1;
    for (uint32_t id = UI_PAGE; id <= UI_LAST; ++id) {
        const FxUiControl *c = &sim_controls[id];
        if (c->id != id || !drawable(c->label) || !drawable(c->text)) ui_valid = 0;
        if (c->kind == FX_UI_CHOICE) {
            if (c->option_count == 0u || c->option_count > 8u) ui_valid = 0;
            for (uint32_t k = 0u; k < c->option_count; ++k)
                if (!drawable(c->options[k])) ui_valid = 0;
        }
    }
    ok(ui_valid, "all registered UI_PAGE..UI_STATUS controls valid (<=8 opts, <=27 chars, CJK-safe)");

    /* 6b. Enable C15+C30 mod (m=1), C15=20 fps (c=1), Pre-cap On 0.4 s (p=2, t=4) */
    sim_next_ev = (FxUiEvent){ .serial = 1u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);
    sim_next_ev = (FxUiEvent){ .serial = 2u, .control = UI_C15, .event = FX_INPUT_CHANGE, .value = 1u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);
    sim_next_ev = (FxUiEvent){ .serial = 3u, .control = UI_PRECAP, .event = FX_INPUT_CHANGE, .value = 2u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);
    sim_next_ev = (FxUiEvent){ .serial = 4u, .control = UI_PRE_DEC, .event = FX_INPUT_ACTIVATE, .value = 0u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);

    ok(hm == 1u && c15 == 1u && pm == 2u && pt == 4u, "UI events updated hm=1, c15=1 (20fps), pm=2, pt=4 (0.4s)");
    ok(cur_armed == 1u && sim_read_pa(SIM_STATE_VA + 4u, 4u) == 1u, "HSFC armed == 1");
    ok(sim_all_hooks_installed(), "all 18 .text + 17 .data ptrs + 6 .data words installed");
    ok((uint32_t)sim_read_pa(zfb_dword_va[0], 4u) == 30u, "0x0A02AE777C raised to 30 for C20");
    ok((uint32_t)sim_read_pa(zfb_dword_va[1], 4u) == 0x7022u, "C15 tile ID patched to 0x7022 (C20)");
    ok(orig_d3 == 1u && sim_ds_d3 == 2u, "orig_d3=1 saved and DS 0x02001945 synced to 2 (0.5s bucket for 0.4s)");
    ok(sim_bits_zero_in_hsfc == 0u, "DS 0x0600040A still never 0 in C15 while modded");
    ok(sim_have_sel == 1u && strstr(sim_saved_sel, "m=1 c=1") != 0, "zfbs.sel persisted on card");

    /* 6b2. Simulated EL1 payload counter updates surface on UI_STATUS via ST_STAT_NEF/ST_STAT_ERR */
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, n_nef), 42u, 4u);
    for (unsigned p = 0; p < POLL_EVERY + 2u; ++p) {
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        if (strcmp(sim_controls[UI_STATUS].text, "Live: 42 NEF, 0 err") == 0) break;
    }
    ok(strcmp(sim_controls[UI_STATUS].text, "Live: 42 NEF, 0 err") == 0 && drawable(sim_controls[UI_STATUS].text),
       "sim poll: UI_STATUS shows Live: 42 NEF, 0 err");
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, n_nef), 0u, 4u);
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, n_fail), 12u, 4u);
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, last_err), (uint32_t)(-24), 4u);
    for (unsigned p = 0; p < POLL_EVERY + 2u; ++p) {
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        if (strcmp(sim_controls[UI_STATUS].text, "Err -24: 0 NEF, 12 fail") == 0) break;
    }
    ok(strcmp(sim_controls[UI_STATUS].text, "Err -24: 0 NEF, 12 fail") == 0 && drawable(sim_controls[UI_STATUS].text),
       "sim poll: UI_STATUS shows Err -24: 0 NEF, 12 fail");
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, n_fail), 0u, 4u);
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, last_err), 0u, 4u);

    /* 6c. Busy-guard holdoff (ZF_BUSY_FRAMES, tracked, and 200 ms quiet gap) then clean full restore */
    sim_write_pa(ZF_BUSY_FRAMES, 3u, 4u); /* simulate active HSFC ring frames */
    sim_next_ev = (FxUiEvent){ .serial = 5u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 0u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 300u);
    ok(cur_armed == 0u && sim_read_pa(SIM_STATE_VA + 4u, 4u) == 0u, "Off (stock): disarmed immediately even while busy");
    ok((uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[0]), 4u) == zfb_text_new[0], "Off (stock): .text hooks held while ZF_BUSY_FRAMES != 0");

    /* Still held if tracked != 0 even when ZF_BUSY_FRAMES == 0 and kept == 0 */
    sim_write_pa(ZF_BUSY_FRAMES, 0u, 4u);
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, tracked), 1u, 4u);
    now_ms += 250u;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
    ok((uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[0]), 4u) == zfb_text_new[0], "Off (stock): .text hooks held while state.tracked != 0");

    /* Clear tracked: first quiet pass arms timer; <200 ms poll still holds; >=200 ms poll restores */
    sim_write_pa(SIM_STATE_VA + offsetof(struct zfb_state, tracked), 0u, 4u);
    now_ms += 50u;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 40u);
    ok(quiet_passes == 1u && (uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[0]), 4u) == zfb_text_new[0],
       "Off (stock): first quiet pass recorded, waiting >=200 ms before unpatching");
    now_ms += 50u;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 40u);
    ok(quiet_passes == 1u && (uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[0]), 4u) == zfb_text_new[0],
       "Off (stock): poll <200 ms keeps quiet_passes==1 and holds hooks");
    for (int pass = 0; pass < 6 && !sim_all_hooks_equal_orig(); ++pass) {
        now_ms += 220u;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
    }
    ok(sim_all_hooks_equal_orig(), "Off (stock): every .text word, .data pointer, and .data word restored to stock");
    ok(sim_ds_d3 == 1u, "Off (stock): DS 0x02001945 restored to saved orig_d3");

    /* 6d. Restart with hooks live reuses state & caves without overwriting live Cave A/B */
    sim_next_ev = (FxUiEvent){ .serial = 6u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
    sim_has_ev = 1;
    sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);
    ok(cur_armed == 1u && sim_all_hooks_installed(), "re-armed before simulated module restart");
    {
        const uint32_t uploads_before = sim_cave_uploads;
        sim_reset_module_globals();
        now_ms += 500u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(reuse_state == 1u && caves_ready == 1u && cur_armed == 1u && sim_cave_uploads == uploads_before,
           "restart with live hooks reuses existing state & skips live cave overwrite");
    }

    /* 6e. Foreign firmware hook word rejected cleanly while H+ still works */
    sim_reset_module_globals();
    sim_init_stock_fw();
    sim_write_pa(sim_va_to_pa(zfb_text_va[7]), 0xdeadbeefu, 4u);
    sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ selected */
    now_ms = 5000u;
    sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
    ok(hsfc_ok == 0u && pre_ok == 1u && tab_ok == 1u && sim_ds_bits == 0u,
       "foreign HSFC hook word disables HSFC cleanly while H+ 12-bit RAW still works");

    /* 6f. Cold boot with saved v0.4 zfbs.sel (m=1) restores settings, arms hooks & syncs d3/post */
    sim_reset_module_globals();
    sim_init_stock_fw();
    strcpy(sim_saved_sel, "zf-burst h=1 s=2 m=1 c=1 k=2 b=4 p=2 t=7 r=2 d=1 o=2\n");
    sim_have_sel = 1u;
    now_ms = 7000u;
    sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
    ok(have_main == 1u && on == 1u && sp == 2u && hm == 1u && c15 == 1u && c30 == 2u &&
       rc == 4u && pm == 2u && pt == 7u && pr == 2u && orig_d3 == 1u && orig_post == 2u,
       "cold boot zfbs.sel reload restores all v0.4 settings");
    ok(cur_armed == 1u && sim_all_hooks_installed() &&
       (uint32_t)sim_read_pa(SIM_STATE_VA + offsetof(struct zfb_state, flags), 4u) == (ZFB_F_RAWMOD | ZFB_F_GRADE) &&
       sim_ds_d3 == 3u && sim_ds_post == 0u && (uint32_t)cur[0] == 62u,
       "cold boot zfbs.sel reload installs hooks, arms RAW+speed+precap, syncs d3/post & H+ 16 fps");

    /* 7a. P0-3: Hot-restart with live hooks & reuse_state==0 fails closed and NEVER overwrites Cave A/B */
    {
        /* Currently hooks are installed from 6f; corrupt Cave A version word so reuse_state stays 0 */
        const uint64_t ca_pa0 = sim_va_to_pa(ZFB_CAVE_A_VA);
        sim_write_pa(ca_pa0 + 4u, ZFB_PAYLOAD_VERSION + 1u, 4u);
        const uint32_t uploads_before = sim_cave_uploads;
        sim_reset_module_globals();
        now_ms += 500u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(reuse_state == 0u && hsfc_ok == 0u && caves_ready == 0u,
           "P0-3: live hooks with reuse_state==0 fails closed (hsfc_ok=0, caves_ready=0)");
        ok(hsfc_err && strcmp(hsfc_err, "Live hooks: reboot") == 0 && drawable(hsfc_err),
           "P0-3: live hooks fail-closed error string <=27 chars & CJK-safe");
        ok(sim_cave_uploads == uploads_before,
           "P0-3: Cave A/B NEVER overwritten while hooks are live");
    }

    /* 7b. P1-2: 100x H+ <-> non-H+ toggles never trip set_count; transient err clears; fatal err stays */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        now_ms = 10000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        int all_toggles_ok = 1;
        for (unsigned iter = 0; iter < 100u; ++iter) {
            /* Switch to H+ (12-bit -> 0) */
            sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u);
            for (unsigned p = 0; p < POLL_EVERY + 1u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
            if (sim_ds_bits != 0u || err != 0 || set_count != 0u) { all_toggles_ok = 0; break; }
            /* Switch to CH (14-bit -> 1) */
            sim_write_pa(REL_B_VA, (uint64_t)1u << 32, 8u);
            for (unsigned p = 0; p < POLL_EVERY + 1u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
            if (sim_ds_bits != 1u || err != 0 || set_count != 0u) { all_toggles_ok = 0; break; }
        }
        ok(all_toggles_ok, "P1-2: 100x H+ <-> CH toggles (200 sets) never trip RawAdBits set_count");

        /* ST_REL_A read error fails safe to 14-bit (RawAdBits=1), sets transient err, then clears on next clean poll */
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u);
        for (unsigned p = 0; p < POLL_EVERY + 1u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        ok(sim_ds_bits == 0u && err == 0, "P1-2/3: in H+ with 12-bit active before ST_REL_A fault");
        sim_fail_read_va = REL_A_VA; sim_fail_read_cnt = 1u;
        for (unsigned p = 0; p < POLL_EVERY + 1u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        ok(sim_ds_bits == 1u && err != 0, "P1-3: ST_REL_A failure restores RawAdBits=1 (fail-safe) & sets transient err");
        for (unsigned p = 0; p < POLL_EVERY + 1u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        ok(sim_ds_bits == 0u && err == 0, "P1-2: transient mode-read err auto-clears on next clean poll");

        /* Fatal preflight error stays sticky */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_write_pa(sim_va_to_pa(k_pre_va[0]), 0xdeadbeefu, 4u);
        now_ms += 100u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(err != 0 && err_fatal == 1u && strcmp(err, "Wrong firmware, inactive") == 0,
           "P1-2: fatal preflight error remains set & err_fatal==1");
    }

    /* 7c. P1-3: Movie mode (ZF_PHOTO_MOVIE==1) forces RawAdBits=1 & hides H+ status; B&W (2) keeps H+ */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ */
        sim_write_pa(ZF_PHOTO_MOVIE, 0u, 4u);
        now_ms = 12000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(sim_ds_bits == 0u && strncmp(sim_controls[UI_STATUS].text, "H+, 12-bit", 10) == 0,
           "P1-3 Movie: H+ photo mode sets RawAdBits=0 & shows H+, 12-bit");
        sim_write_pa(ZF_PHOTO_MOVIE, 1u, 4u); /* switch lever to Movie */
        for (unsigned p = 0; p < POLL_EVERY + 2u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        ok(sim_ds_bits == 1u && !in_hplus() && strncmp(sim_controls[UI_STATUS].text, "H+", 2) != 0 &&
           drawable(sim_controls[UI_STATUS].text),
           "P1-3 Movie: ZF_PHOTO_MOVIE==1 restores RawAdBits=1 & clears H+ status");
        sim_write_pa(ZF_PHOTO_MOVIE, 2u, 4u); /* B&W photo mode (!= 1) */
        for (unsigned p = 0; p < POLL_EVERY + 2u; ++p) sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        ok(sim_ds_bits == 0u && in_hplus(), "P1-3 Movie: B&W photo mode (ZF_PHOTO_MOVIE==2) keeps H+ 12-bit");
    }

    /* 7d. P1-3: FX_EVENT_STOP during ST_REST_POST while armed disarms & restores ALL 41 hooks */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        strcpy(sim_saved_sel, "zf-burst h=1 s=0 m=1 c=1 k=0 b=0 p=0 t=5 r=2 d=9 o=2\n");
        sim_have_sel = 1u;
        now_ms = 14000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(cur_armed == 1u && post_overridden == 1u && sim_all_hooks_installed(),
           "P1-3 ST_REST_POST setup: armed with post_overridden=1");
        sim_next_ev = (FxUiEvent){ .serial = 10u, .control = UI_POST, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        ok(sim_run_until_stage(&now_ms, FX_EVENT_TICK, ST_REST_POST, 1000u),
           "P1-3 ST_REST_POST: reached in-flight ST_REST_POST while armed");
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && cur_armed == 0u && sim_all_hooks_equal_orig() && sim_ds_post == 2u && sim_ds_bits == 1u,
           "P1-3 ST_REST_POST: FX_EVENT_STOP disarms & restores all 41 hooks, post & RawAdBits");
    }

    /* 7e. P1-3: FX_EVENT_STOP during interactive disarm initializes stop_deadline_ms & preserves 200 ms quiet guard */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        strcpy(sim_saved_sel, "zf-burst h=1 s=0 m=1 c=1 k=0 b=0 p=0 t=5 r=0 d=9 o=9\n");
        sim_have_sel = 1u;
        now_ms = 16000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_next_ev = (FxUiEvent){ .serial = 11u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(cur_armed == 0u && quiet_passes == 1u, "P1-3 STOP-in-disarm setup: pass 1 recorded");
        const uint64_t t_pass1 = last_quiet_ms;
        now_ms = t_pass1 + 10u;
        /* Enter ST_DIS_BUSY_RD interactively on next poll */
        ok(sim_run_until_stage(&now_ms, FX_EVENT_TICK, ST_DIS_BUSY_RD, 400u),
           "P1-3 STOP-in-disarm: entered ST_DIS_BUSY_RD interactively");
        /* Deliver FX_EVENT_STOP while ST_DIS_BUSY_RD is pending */
        FxServiceModule api;
        memset(&api, 0, sizeof(api));
        api.base.bytes = sizeof(api); api.service_abi = FX_SERVICE_ABI;
        api.owner = 1u; api.generation = 1u; api.capabilities = FX_SDK_CAPS;
        api.exchange = &sim_ex; api.event = FX_EVENT_STOP;
        sim_service_req(&sim_ex.request, &sim_ex.reply);
        api.time_ms = now_ms;
        (void)fenestra_module_entry(&api.base);
        ok(stopping == 1u && stop_deadline_ms == now_ms + STOP_BUDGET_MS,
           "P1-3 STOP-in-disarm: stop_deadline_ms initialized to now_ms + STOP_BUDGET_MS");
        /* Run for 50 ms (< 200 ms quiet gap) -> hooks MUST still be installed! */
        for (unsigned step = 0; step < 30u; ++step) {
            if (client.pending) sim_service_req(&sim_ex.request, &sim_ex.reply);
            now_ms += 1u;
            api.event = FX_EVENT_TICK; api.time_ms = now_ms;
            (void)fenestra_module_entry(&api.base);
        }
        ok(now_ms - t_pass1 < QUIET_GAP_MS && !sim_all_hooks_equal_orig(),
           "P1-3 STOP-in-disarm: 200 ms quiet guard NOT bypassed after FX_EVENT_STOP");
        now_ms = t_pass1 + QUIET_GAP_MS + 10u;
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && sim_all_hooks_equal_orig(),
           "P1-3 STOP-in-disarm: restores all hooks after >=200 ms quiet gap");
    }

    /* 7f. P1-3: FX_BUSY + FX_EVENT_STOP immediately enters stop flow without re-submitting non-stop stage */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        now_ms = 18000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_next_ev = (FxUiEvent){ .serial = 12u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        ok(sim_run_until_stage(&now_ms, FX_EVENT_TICK, ST_ARM_WRITE, 2000u),
           "P1-3 FX_BUSY+STOP: reached in-flight ST_ARM_WRITE");
        sim_busy_once = 1u;
        sim_service_req(&sim_ex.request, &sim_ex.reply);
        FxServiceModule api;
        memset(&api, 0, sizeof(api));
        api.base.bytes = sizeof(api); api.service_abi = FX_SERVICE_ABI;
        api.owner = 1u; api.generation = 1u; api.capabilities = FX_SDK_CAPS;
        api.exchange = &sim_ex; api.event = FX_EVENT_STOP; api.time_ms = now_ms;
        (void)fenestra_module_entry(&api.base);
        ok(stopping == 1u && in_stop_flow(stage) && cur_armed == 0u,
           "P1-3 FX_BUSY+STOP: entered stop flow immediately, did NOT re-submit ST_ARM_WRITE");
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && cur_armed == 0u && sim_all_hooks_equal_orig(),
           "P1-3 FX_BUSY+STOP: completed stop cleanly with all hooks restored");
    }

    /* 7g. P1-3: ST_DISARM_W failure never unpatches hooks while armed==1; retries & succeeds once IPC recovers */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        strcpy(sim_saved_sel, "zf-burst h=1 s=0 m=1 c=1 k=0 b=0 p=0 t=5 r=0 d=9 o=9\n");
        sim_have_sel = 1u;
        now_ms = 20000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_fail_write_pa = SIM_STATE_VA + 4u; sim_fail_write_cnt = 1u;
        sim_next_ev = (FxUiEvent){ .serial = 13u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(cur_armed == 1u && hsfc_dirty == 1u && hooks_live_count() == ZFB_TEXT_HOOK_COUNT &&
           ptrs_live_count() == ZFB_DATA_PTR_COUNT &&
           (uint32_t)sim_read_pa(sim_va_to_pa(zfb_text_va[0]), 4u) == zfb_text_new[0],
           "P1-3 ST_DISARM_W fail: leaves cur_armed==1 & hooks intact (no unpatch while armed!)");
        /* Next poll succeeds in disarming and after 200 ms restores all hooks */
        for (int pass = 0; pass < 8 && !sim_all_hooks_equal_orig(); ++pass) {
            now_ms += 220u;
            sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
        }
        ok(cur_armed == 0u && sim_all_hooks_equal_orig(),
           "P1-3 ST_DISARM_W fail: retries on next poll and restores cleanly");
    }

    /* 7h. P1-3: ST_ARM_WRITE failure keeps hsfc_dirty==1 and retries arming on next poll */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        now_ms = 22000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_fail_write_pa = SIM_STATE_VA + 4u; sim_fail_write_cnt = 1u;
        sim_next_ev = (FxUiEvent){ .serial = 14u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 1500u);
        ok(cur_armed == 0u && hsfc_dirty == 1u,
           "P1-3 ST_ARM_WRITE fail: keeps hsfc_dirty==1 while cur_armed==0");
        for (unsigned p = 0; p < POLL_EVERY + 2u && !cur_armed; ++p)
            sim_run_until_idle(&now_ms, FX_EVENT_TICK, 1500u);
        ok(cur_armed == 1u && hsfc_dirty == 0u,
           "P1-3 ST_ARM_WRITE fail: retries on next poll and arms cleanly");
    }

    /* 7i. P1-3: ST_INST_TH_W mid-install fail updates UI via shown_sig(hsfc_ok) AND to_stop() restores partial hooks */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        now_ms = 24000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_fail_write_pa = sim_va_to_pa(zfb_text_va[5]); sim_fail_write_cnt = 1u;
        sim_next_ev = (FxUiEvent){ .serial = 15u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
        ok(hsfc_ok == 0u && caves_ready == 1u && hooks_live_count() == 5u,
           "P1-3 ST_INST_TH_W fail: hsfc_ok=0, caves_ready preserved, 5 partial hooks tracked");
        ok(strcmp(sim_controls[UI_STATUS].text, "hook write") == 0 && drawable(sim_controls[UI_STATUS].text),
           "P1-3 ST_INST_TH_W fail: shown_sig includes hsfc_ok -> UI refreshes to show hsfc_err");
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && sim_all_hooks_equal_orig(),
           "P1-3 ST_INST_TH_W fail: FX_EVENT_STOP still restores all partial hooks, ptrs & dwords");
    }

    /* 7j. P1-3: Stock d3 protection (ST_READ_ORIG_D3 fail, ST_D3_ALT STOP, ST_D3_SET fail) */
    {
        /* 7j-1: ST_READ_ORIG_D3 fail does NOT fabricate orig_d3=0 or mutate DS_PRE_BURST */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_ds_d3 = 2u;
        now_ms = 26000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_fail_ds_get_id = DS_PRE_BURST; sim_fail_ds_get_cnt = 1u;
        sim_next_ev = (FxUiEvent){ .serial = 16u, .control = UI_PRECAP, .event = FX_INPUT_CHANGE, .value = 2u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        sim_next_ev = (FxUiEvent){ .serial = 17u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
        ok(orig_d3 == 9u && d3_overridden == 0u && sim_ds_d3 == 2u,
           "P1-3 d3: ST_READ_ORIG_D3 fail does NOT fabricate orig_d3 or mutate DS_PRE_BURST");

        /* 7j-2: FX_EVENT_STOP during ST_D3_ALT restores orig_d3 (not stuck at synthetic alt_d3_val) */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_ds_d3 = 1u;
        now_ms = 28000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_next_ev = (FxUiEvent){ .serial = 18u, .control = UI_PRECAP, .event = FX_INPUT_CHANGE, .value = 2u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        sim_next_ev = (FxUiEvent){ .serial = 19u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        ok(sim_run_until_stage(&now_ms, FX_EVENT_TICK, ST_D3_ALT, 2000u),
           "P1-3 d3: reached in-flight ST_D3_ALT");
        ok(d3_overridden == 1u, "P1-3 d3: d3_overridden set BEFORE ST_D3_ALT completes");
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && sim_ds_d3 == 1u && sim_all_hooks_equal_orig(),
           "P1-3 d3: FX_EVENT_STOP during ST_D3_ALT restores stock orig_d3=1");

        /* 7j-3: ST_D3_SET fail when returning to pm==0 keeps orig_d3 & d3_overridden intact */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_ds_d3 = 2u;
        now_ms = 30000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_next_ev = (FxUiEvent){ .serial = 20u, .control = UI_PRECAP, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 500u);
        sim_next_ev = (FxUiEvent){ .serial = 21u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
        ok(orig_d3 == 2u && d3_overridden == 1u && sim_ds_d3 == 0u, "P1-3 d3 setup: overridden to 0");
        /* Now return pm=0, let ST_D3_ALT succeed, fail ST_D3_SET */
        sim_next_ev = (FxUiEvent){ .serial = 22u, .control = UI_PRECAP, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        ok(sim_run_until_stage(&now_ms, FX_EVENT_TICK, ST_D3_SET, 1000u),
           "P1-3 d3: reached in-flight ST_D3_SET returning to pm=0");
        sim_fail_ds_set_id = DS_PRE_BURST; sim_fail_ds_set_cnt = 1u;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(orig_d3 == 2u && d3_overridden == 1u && d3_dirty == 1u,
           "P1-3 d3: ST_D3_SET fail preserves orig_d3 & d3_overridden for retry");
    }

    /* 7k. P2: Off -> On (busy) -> Off requires 2 fresh quiet passes (no single-sample bypass) */
    {
        sim_reset_module_globals();
        sim_init_stock_fw();
        strcpy(sim_saved_sel, "zf-burst h=1 s=0 m=1 c=1 k=0 b=0 p=0 t=5 r=0 d=9 o=9\n");
        sim_have_sel = 1u;
        now_ms = 32000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        /* Off -> pass 1 recorded */
        sim_next_ev = (FxUiEvent){ .serial = 23u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(cur_armed == 0u && quiet_passes == 1u, "P2 Off->On(busy)->Off: pass 1 recorded");
        /* Flip On while busy -> cur_armed stays 0, quiet_passes MUST be reset to 0 */
        sim_write_pa(ZF_BUSY_FRAMES, 2u, 4u);
        sim_next_ev = (FxUiEvent){ .serial = 24u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(cur_armed == 0u && quiet_passes == 0u, "P2 Off->On(busy)->Off: quiet_passes reset to 0 on On");
        /* Advance >= 250 ms, clear busy, flip Off -> MUST record pass 1 first and NOT unpatch yet! */
        now_ms += 250u;
        sim_write_pa(ZF_BUSY_FRAMES, 0u, 4u);
        sim_next_ev = (FxUiEvent){ .serial = 25u, .control = UI_CMOD, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        sim_run_one_pass(&now_ms, FX_EVENT_TICK, 500u);
        ok(quiet_passes == 1u && !sim_all_hooks_equal_orig(),
           "P2 Off->On(busy)->Off: holds hooks after 1st quiet pass (requires 2nd pass >=200 ms later)");
        for (int pass = 0; pass < 6 && !sim_all_hooks_equal_orig(); ++pass) {
            now_ms += 220u;
            sim_run_until_idle(&now_ms, FX_EVENT_TICK, 2000u);
        }
        ok(sim_all_hooks_equal_orig(), "P2 Off->On(busy)->Off: unpatches cleanly after 2nd quiet pass");
    }

    /* 7l. P2: ST_SAVE_WRITE error check, compact large last_err formatting, and !files_h + HSFC init fail -> to_poll() */
    {
        /* Compact large last_err formatting (<=27 chars, zero mid-word clip, zero CJK-banned glyphs) */
        char s[64];
        format_counter_status(s, sizeof(s), 123u, 45u, 0x04350080);
        ok(strcmp(s, "Err 0x4350080: 123N 45F") == 0 && drawable(s),
           "P2 format_counter_status: large positive 32-bit last_err compact hex <=27 & CJK-safe");
        format_counter_status(s, sizeof(s), 99999u, 99999u, -2147483647 - 1);
        ok(strcmp(s, "Err 0x80000000: 9999N 9999F") == 0 && drawable(s),
           "P2 format_counter_status: INT32_MIN + max counts exact 27 chars & CJK-safe");
        format_counter_status(s, sizeof(s), 1000u, 1000u, -9999);
        ok(strcmp(s, "Err -9999: 1000N 1000F") == 0 && drawable(s),
           "P2 format_counter_status: 4-digit decimal err + large counts compact <=27 & CJK-safe");

        /* ST_SAVE_WRITE failure retries & clears have_main when all 3 tries fail */
        sim_reset_module_globals();
        sim_init_stock_fw();
        now_ms = 34000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        sim_fail_file_write_cnt = 1u;
        sim_next_ev = (FxUiEvent){ .serial = 26u, .control = UI_HMODE, .event = FX_INPUT_CHANGE, .value = 0u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 1000u);
        ok(have_main == 1u && save_pending == 0u && strstr(sim_saved_sel, "h=0") != 0,
           "P2 ST_SAVE_WRITE: 1st write fail retries and persists zfbs.sel");
        sim_fail_file_write_cnt = 5u;
        sim_next_ev = (FxUiEvent){ .serial = 27u, .control = UI_HMODE, .event = FX_INPUT_CHANGE, .value = 1u };
        sim_has_ev = 1;
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 1000u);
        ok(have_main == 0u && save_pending == 0u,
           "P2 ST_SAVE_WRITE: 3 consecutive write failures clear have_main instead of falsely succeeding");

        /* Boot fallback when !files_h and HSFC init fails jumps straight to to_poll() */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_fail_open_files = 1u;
        sim_fail_open_mem = 1u;
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ selected */
        now_ms = 36000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(files_h == 0u && hsfc_ok == 0u && sim_ds_bits == 0u,
           "P2 boot fallback: !files_h + HSFC init fail runs to_poll() immediately & syncs H+ 12-bit");
    }

    /* 7m. NVRAM-write suppression for DS 0x0600040A (RawAdBits) */
    {
        /* (a) Normal startup masks 0x0A02954218 (2 -> 0) before allowing DS 0x0600040A = 0 in H+ */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ selected */
        now_ms = 38000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(nvram_ok == 1u && nvram_masked == 1u && nvram_cur == 0u,
           "NVRAM(a): normal startup sets nvram_ok=1, nvram_masked=1, nvram_cur=0");
        ok(sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 0u,
           "NVRAM(a): 0x0A02954218 masked 2 -> 0");
        ok(sim_ds_bits == 0u && sim_nvram_ds_bits == 1u,
           "NVRAM(a): H+ sets RAM DS 0x0600040A = 0 while NVRAM stays 14-bit (1)");

        /* (d) FX_EVENT_STOP restores DS 0x0600040A = 1 AND restores 0x0A02954218 = 2 */
        sim_run_to_stop_done(&now_ms, 2000u);
        ok(stage == ST_DONE && sim_ds_bits == 1u && sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 2u,
           "NVRAM(d): FX_EVENT_STOP restores DS 0x0600040A=1 and 0x0A02954218=2");
        ok(nvram_masked == 0u && nvram_cur == 2u,
           "NVRAM(d): module state tracks nvram_masked=0, nvram_cur=2 after STOP");

        /* (b) First-load unconditional 14-bit reset runs BEFORE masking (0x0A02954218=0) and BEFORE H+ 12-bit */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_ds_bits = 0u;
        sim_nvram_ds_bits = 0u;
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* already in H+ at boot */
        now_ms = 40000u;
        ok(sim_run_until_stage(&now_ms, FX_EVENT_INIT, ST_OPEN_TRANS, 1000u),
           "NVRAM(b): reached ST_OPEN_TRANS right after ST_INIT_14BIT");
        ok(sim_ds_bits == 1u && sim_nvram_ds_bits == 1u && sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 2u,
           "NVRAM(b): ST_INIT_14BIT reset DS 0x0600040A=1 in RAM+NVRAM BEFORE sz=0 masking or H+ 12-bit");
        sim_run_until_idle(&now_ms, FX_EVENT_TICK, 4000u);
        ok(sim_nvram_ds_bits == 1u && sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 0u,
           "NVRAM(b): after ST_INIT_14BIT, NVRAM stays 14-bit (1) while sz is masked to 0");
        ok(sim_ds_bits == 0u,
           "NVRAM(b): after ST_INIT_14BIT + mask, H+ enters 12-bit in RAM without touching NVRAM");

        /* (c1) Foreign NVRAM_DSID_VA still resets 0->1 on first load, refuses to mask, refuses 0x0600040A=0 */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_ds_bits = 0u;
        sim_nvram_ds_bits = 0u;
        sim_write_pa(sim_va_to_pa(NVRAM_DSID_VA), UINT64_C(0x0000009206000499), 8u);
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ selected */
        now_ms = 42000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(nvram_ok == 0u && nvram_masked == 0u && sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 2u,
           "NVRAM(c1): foreign NVRAM_DSID_VA refuses to mask 0x0A02954218");
        ok(sim_ds_bits == 1u && sim_nvram_ds_bits == 1u && want_bits() == 1u,
           "NVRAM(c1): foreign NVRAM_DSID_VA still resets DS 0x0600040A=1 on first load & refuses 0 in H+");

        /* (c2) Foreign 0x40FDDDF0 refuses to mask AND refuses to set 0x0600040A = 0 */
        sim_reset_module_globals();
        sim_init_stock_fw();
        sim_write_pa(sim_va_to_pa(NVRAM_INSN_VA), UINT32_C(0xd503201f), 4u);
        sim_write_pa(REL_B_VA, (uint64_t)2u << 32, 8u); /* H+ selected */
        now_ms = 44000u;
        sim_run_until_idle(&now_ms, FX_EVENT_INIT, 4000u);
        ok(nvram_ok == 0u && nvram_masked == 0u && sim_read_pa(sim_va_to_pa(NVRAM_SZ_VA), 4u) == 2u,
           "NVRAM(c2): foreign 0x40FDDDF0 refuses to mask 0x0A02954218");
        ok(sim_ds_bits == 1u && want_bits() == 1u,
           "NVRAM(c2): foreign 0x40FDDDF0 refuses to set DS 0x0600040A = 0 in H+");
    }

    printf("%s (%d checks, %d failures)\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
