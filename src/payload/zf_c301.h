/* Nikon Zf C 3.01 addresses used by the zf-burst EL1 payload (stock EG and the Fenestra link81 cores are identical at every one).
 * Shared by the payload (src/payload/) and the generator (tools/generate_payload.py). */
#ifndef ZF_C301_H
#define ZF_C301_H

/* ---- caves (DRAM-remapped .text, RX at EL1, written through their PA alias) */
#define ZF_CAVE_A            0x4126D000ull   /* 12 KiB: entry.S + hsfc.c */
#define ZF_CAVE_B            0x41274000ull   /* 12 KiB: nef.c */
#define ZF_CAVE_BYTES        0x3000u

/* ---- Data Store RAM slots (u32) */
#define ZF_DS_QUALITY        0x0A03E4AB14ull /* 0x06000404: 0 RAW+JPEG/HEIF, 1 RAW, 3 JPEG/HEIF */
#define ZF_DS_GRADE          0x0A03E4AB18ull /* 0x06000405: 0 Fine, 1 Normal, 2 Basic */
#define ZF_DS_STAR           0x0A03E4AB1Cull /* 0x06000406: 1 = optimal quality (star) */
#define ZF_DS_SIZE           0x0A03E4AB20ull /* 0x06000407: 0 L, 1 M, 2 S */
#define ZF_DS_RAWCOMP        0x0A03E4AB28ull /* 0x06000409: 1 Lossless, 3 HE*, 4 HE */
#define ZF_DS_AREA           0x0A03E4AF88ull /* 0x07000500: 0 FX, 1 DX, 4 16:9, 8 1:1 */
#define ZF_DS_TONE           0x0A03E4E418ull /* 0x06000F22: 1 = HLG */
#define ZF_DS_SUBMODE        0x0A03E5C250ull /* key 0x1F26: 3 C30, 6 C15 */
#define ZF_HSFC_MODE         0x0A03CCF888ull /* HSFC global release mode (3 C30, 6 C15) */
#define ZF_HSFC_LOCK_FLAG    0x0A03CD0C10ull /* Pred 0x8 HSFC active flag */
#define ZF_REL_CONT          0x0A03CD9188ull /* key 0x2000: 1 continuous */
#define ZF_PHOTO_MOVIE       0x0A03CD9170ull /* 1 = movie */
#define ZF_SENSOR_REQ_CLASS  0x0A02ADA8CCull /* req[0x44]: 5 = movie class */

/* ---- HSFC RAW ring */
#define ZF_G_REQ             0x0A03C7D8A0ull /* +0 lane, +0xB8 TENC rate index */
#define ZF_SLOT_TABLE        0x0A02B3CA30ull /* u32[4] stock ring slot bytes, mode 3..6 */
#define ZF_SLOT_FX_HE        0x008E0800u     /* stock FX slot = 2 granules */
#define ZF_SLOT_SLACK        0x0001DA00u
#define ZF_POOL_BASE         0x861E15A00ull  /* pool 0x3E BUFFER_EXT base */
#define ZF_POOL_GRAN         0x00470400u
#define ZF_POOL_GRANULES     450u
#define ZF_RAW_W             6064u
#define ZF_RAW_H             4040u
#define ZF_HSFC_BUF_UNROUNDED 0x0A029323B8ull /* min(w20, card_rem - pre) before ceil10/top-decade snap */
#define ZF_HSFC_BUF_DISP_RAW 0x0A029323E0ull  /* buffer display raw count read on DCF refresh */

/* ---- native functions called by the payload */
#define ZF_FN_PROP_GET       0x403F6118ull   /* (dsid) -> u32 */
#define ZF_FN_ALLOC_SLOT     0x41011234ull   /* (frame, pool, bytes) -> E */
#define ZF_FN_TDEC_START     0x40E4D2D8ull   /* (cfg, cb) */
#define ZF_FN_RING_FREE      0x41018444ull   /* (E) */
#define ZF_FN_READY_MARGIN   0x40E665ACull   /* () -> 12 */
#define ZF_FN_WRITE_ENTRY    0x406CA9C8ull   /* (sink, fmt, J) */
#define ZF_FN_RULE           0x403A755Cull   /* (group, page) -> 1 disabled */
#define ZF_FN_D3_SLOT3       0x40523328ull   /* stock wid 0x1B0 slot 3 */
#define ZF_FN_RAWREC_SLOT3   0x405E7FF8ull   /* stock wid 0x33 slot 3 */
#define ZF_FN_PRED7          0x4039E8D4ull   /* Pred 0x7 helper */
#define ZF_FN_SUB_39E65C     0x4039E65Cull   /* Pred 0x9 second helper */
#define ZF_FN_IMENU_TILE     0x404B7A8Cull   /* () -> active i-menu tile id */
#define ZF_FN_PA_TO_VA       0x41146EC4ull   /* (pa_handle) -> cpu_va */
#define ZF_FN_DCACHE_INV_EX  0x40D30DECull   /* (va, bytes, limit=0 skips 0x88000 assert) */
#define ZF_FN_DCACHE_CLEAN_EX 0x40D30E74ull  /* (va, bytes, limit=0 skips 0x88000 assert) */
#define ZF_FN_LOCK           0x4088445Cull   /* (lock, ticks, tries) -> DB_OK */
#define ZF_FN_UNLOCK         0x408844DCull
#define ZF_FN_DB_ADD         0x4086EEF0ull   /* (db, first id, {type, 0, bytes}) -> DB_OK */
#define ZF_FN_DB_CANCEL      0x40869878ull   /* (id) */
#define ZF_FN_DB_REMAIN      0x408734CCull   /* (notify) */
#define ZF_FN_DCF_GET        0x40869504ull   /* (id) -> fo */
#define ZF_FN_DCF_PUT        0x408696A0ull   /* (fo) */
#define ZF_FN_BUF_PUBLISH    0x40F6125Cull   /* (disp, arg1) -> u64 */
#define ZF_FN_EXPAND         0x4087E524ULL   /* (plan, out) -> void, entry 0xA9BE53F5 */
#define ZF_DB_OK             0x04350080u
#define ZF_G_CREATE_LOCK     0x0A049E6BE8ull
#define ZF_G_DB              0x0A049E6CF0ull /* [0] SD, [1] microSD */
#define ZF_G_PLAN            0x0A04A05BE8ULL /* DCF remaining-shots plan (0x30 B for 1 shot) */
#define ZF_G_ROLE            0x0A04A05DBCull /* 0 overflow, 1 backup, 2 RAW pri + JPEG sec, 3 JPEG + JPEG */
#define ZF_G_PRIMARY         0x0A04A05DC0ull
#define ZF_G_WRITER_JOB      0x0A03C967F8ull /* +0x18 R, +0xBC entries left */

/* ---- GUI property service (HN8 quality indicator & i-menu badge) */
#define ZF_REC_TABLE         0x0A029570B8ull /* 0x68-byte records, callback at +0x30 */
#define ZF_FN_GUI_PROP_GET   0x406A5774ull
#define ZF_FN_EVENT_SET      0x406A56E4ull   /* (event_obj, bits) */
#define ZF_FN_CB_QCODE       0x406A735Cull   /* rec[112, 113] */
#define ZF_FN_CB_OCODE       0x406A7438ull   /* rec[114, 115] */
#define ZF_FN_CB_STAR        0x406A7514ull   /* rec[116, 117] */
#define ZF_FN_CB_MODE        0x406A7B0Cull   /* rec[93, 129, 130] */
#define ZF_GUI_QFULL         0x0A03F14324ull
#define ZF_GUI_QCOUNT        0x0A03F14328ull
#define ZF_GUI_QLIST         0x0A03F1432Cull
#define ZF_GUI_EVENT         0x0A03F13D48ull

/* ---- stock continuations of the pre-release / post-release / sensor-fraction jump tables */
#define ZF_STOCK_PRE_C30     0x40F61C30ull
#define ZF_STOCK_PRE_C15     0x40F61C78ull
#define ZF_STOCK_POST_C30    0x40F5DEA0ull
#define ZF_STOCK_POST_C15    0x40F5DED0ull
#define ZF_STOCK_FRAC8       0x41136EA8ull
#define ZF_STOCK_FRAC17      0x41136E60ull
#define ZF_LR_PRED_0X2F      0x403A75D8ULL
#define ZF_C15_TARGET        0x0A02AE777Cull /* stage-2 C15 target fps (stock 15) */

/* ---- menus / icons / text */
#define ZF_RULE_POPUP        0x0A028315A0ull /* rule id shown by the disabled-row popup */
#define ZF_RULE_D3           0x197u
#define ZF_ICON_COUNT        0x0A02822678ull
#define ZF_ICON_TABLE        0x0A0304F5E0ull
#define ZF_TEXT_C15          0x0837u
#define ZF_TEXT_C30          0x0656u

/* ---- busy guard */
#define ZF_BUSY_FSM          0x0A03CCB9F0ull
#define ZF_BUSY_FRAMES       0x0A03CCBA18ull
#define ZF_BUSY_HISTORY      0x0A03CCAE48ull
#define ZF_BUSY_SUBMIT       0x0A03CCE90Cull
#define ZF_BUSY_DEV1         0x0A03CCF264ull
#define ZF_BUSY_DEV2         0x0A03CCF270ull
#define ZF_BUSY_HALF         0x0A0341C9ECull /* top byte */

#endif
