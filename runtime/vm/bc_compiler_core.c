/*
 * bc_compiler_core.c — Core compiler helpers: emission, slots, locals,
 *                       constants, nesting stack, fixups, line map, etc.
 */

#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>
#include "bytecode.h"
#include "bc_compiler_internal.h"
#include "bc_alloc.h"

int bc_compiler_alloc(BCCompiler * cs) {
    memset(cs, 0, sizeof(*cs));
    /* Allocation order matters for post-compact heap fragmentation. The
     * MMBasic page allocator walks top-down, so the FIRST allocations
     * land at the HIGHEST addresses (just below cs/vm). Allocate the
     * five compile-only tables FIRST so they sit at high addresses and,
     * when bc_compiler_compact frees them, the resulting hole is
     * adjacent to vm. Step 2 of compact then alloc-news the shrunk
     * runtime tables into that hole — they cluster contiguously below
     * vm, and the freed-old-runtime positions merge with the heap
     * below into one big contiguous free region. With the opposite
     * order (runtime first, compile-only last) the hole is in the
     * middle of the alive cluster and the post-compact heap is split
     * into ~50% contiguous + scattered fragments. */
    cs->fixups = (BCFixup *)BC_COMPILER_ALLOC(BC_MAX_FIXUPS * sizeof(BCFixup));
    cs->bsite_pending = (BCBridgePending *)BC_COMPILER_ALLOC(BC_MAX_BRIDGE_SITES * sizeof(BCBridgePending));
    cs->linemap = (BCLineMap *)BC_COMPILER_ALLOC(BC_MAX_LINEMAP * sizeof(BCLineMap));
    cs->labelmap = (BCLabelMap *)BC_COMPILER_ALLOC(BC_MAX_LABELS * sizeof(BCLabelMap));
    cs->nest_stack = (BCNestEntry *)BC_COMPILER_ALLOC(BC_MAX_NEST * sizeof(BCNestEntry));
    cs->locals = (BCLocalVar *)BC_COMPILER_ALLOC(BC_MAX_LOCALS * sizeof(BCLocalVar));
    cs->code = (uint8_t *)BC_COMPILER_ALLOC(BC_MAX_CODE);
    cs->constants = (BCConstant *)BC_COMPILER_ALLOC(BC_MAX_CONSTANTS * sizeof(BCConstant));
    cs->const_pool = (uint8_t *)BC_COMPILER_ALLOC(BC_MAX_CONST_BYTES);
    cs->slots = (BCSlot *)BC_COMPILER_ALLOC(BC_MAX_SLOTS * sizeof(BCSlot));
    cs->subfuns = (BCSubFun *)BC_COMPILER_ALLOC(BC_MAX_SUBFUNS * sizeof(BCSubFun));
    cs->subfun_locals_base = (uint16_t *)BC_COMPILER_ALLOC(BC_MAX_SUBFUNS * sizeof(uint16_t));
    cs->local_meta = (BCLocalMeta *)BC_COMPILER_ALLOC(BC_MAX_LOCAL_META * sizeof(BCLocalMeta));
    cs->data_pool = (BCDataItem *)BC_COMPILER_ALLOC(BC_MAX_DATA_ITEMS * sizeof(BCDataItem));
    if (!cs->code || !cs->constants || !cs->const_pool || !cs->slots || !cs->subfuns ||
        !cs->subfun_locals_base ||
        !cs->fixups || !cs->bsite_pending || !cs->linemap || !cs->labelmap || !cs->nest_stack || !cs->locals ||
        !cs->local_meta ||
        !cs->data_pool) {
        bc_compiler_free(cs);
        return -1;
    }
    cs->current_subfun = -1;
    return 0;
}

void bc_compiler_free(BCCompiler * cs) {
    if (cs->code) {
        if (bc_compile_owns(cs->code))
            BC_COMPILER_FREE(cs->code);
        else
            BC_FREE(cs->code);
    }
    if (cs->constants) {
        if (bc_compile_owns(cs->constants))
            BC_COMPILER_FREE(cs->constants);
        else
            BC_FREE(cs->constants);
    }
    if (cs->const_pool) {
        if (bc_compile_owns(cs->const_pool))
            BC_COMPILER_FREE(cs->const_pool);
        else
            BC_FREE(cs->const_pool);
    }
    if (cs->slots) {
        if (bc_compile_owns(cs->slots))
            BC_COMPILER_FREE(cs->slots);
        else
            BC_FREE(cs->slots);
    }
    if (cs->subfuns) {
        if (bc_compile_owns(cs->subfuns))
            BC_COMPILER_FREE(cs->subfuns);
        else
            BC_FREE(cs->subfuns);
    }
    if (cs->subfun_locals_base) {
        if (bc_compile_owns(cs->subfun_locals_base))
            BC_COMPILER_FREE(cs->subfun_locals_base);
        else
            BC_FREE(cs->subfun_locals_base);
    }
    if (cs->fixups) {
        if (bc_compile_owns(cs->fixups))
            BC_COMPILER_FREE(cs->fixups);
        else
            BC_FREE(cs->fixups);
    }
    if (cs->bsite_pending) {
        if (bc_compile_owns(cs->bsite_pending))
            BC_COMPILER_FREE(cs->bsite_pending);
        else
            BC_FREE(cs->bsite_pending);
    }
    if (cs->bsites) BC_FREE(cs->bsites);
    if (cs->bsite_locals) BC_FREE(cs->bsite_locals);
    if (cs->line_starts) BC_FREE(cs->line_starts);
    if (cs->line_targets) BC_FREE(cs->line_targets);
    if (cs->run_labels) BC_FREE(cs->run_labels);
    if (cs->linemap) {
        if (bc_compile_owns(cs->linemap))
            BC_COMPILER_FREE(cs->linemap);
        else
            BC_FREE(cs->linemap);
    }
    if (cs->labelmap) {
        if (bc_compile_owns(cs->labelmap))
            BC_COMPILER_FREE(cs->labelmap);
        else
            BC_FREE(cs->labelmap);
    }
    if (cs->nest_stack) {
        if (bc_compile_owns(cs->nest_stack))
            BC_COMPILER_FREE(cs->nest_stack);
        else
            BC_FREE(cs->nest_stack);
    }
    if (cs->locals) {
        if (bc_compile_owns(cs->locals))
            BC_COMPILER_FREE(cs->locals);
        else
            BC_FREE(cs->locals);
    }
    if (cs->local_meta) {
        if (bc_compile_owns(cs->local_meta))
            BC_COMPILER_FREE(cs->local_meta);
        else
            BC_FREE(cs->local_meta);
    }
    if (cs->data_pool) {
        if (bc_compile_owns(cs->data_pool))
            BC_COMPILER_FREE(cs->data_pool);
        else
            BC_FREE(cs->data_pool);
    }
    memset(cs, 0, sizeof(*cs));
}

/*
 * Compact compiler state after compilation: free compile-only arrays and
 * shrink runtime arrays from MAX to actual size.  This reclaims the bulk
 * of the heap (often >100 KB) so the running program can allocate memory
 * for display buffers, large arrays, etc.
 *
 * Call after bc_compile() returns successfully, before bc_vm_execute().
 */
_Static_assert(BC_MAX_CODE <= 65536, "line_starts holds code offsets in 16 bits");

/* The numbered lines (in order of number; of two lines with one number, the
 * first) and the labels, for the OP_TARGETs of a program to look up at run
 * time. */
static int bc_keep_run_targets(BCCompiler * cs) {
    uint16_t n = 0, i, j;
    for (i = 0; i < cs->linemap_count; i++)
        if (cs->linemap[i].numbered) n++;
    if (n > 0) {
        BCLineTarget * t = (BCLineTarget *)BC_ALLOC((size_t)n * sizeof(BCLineTarget));
        if (!t) return -1;
        for (i = j = 0; i < cs->linemap_count; i++) {
            if (!cs->linemap[i].numbered) continue;
            BCLineTarget e = {cs->linemap[i].lineno, cs->linemap[i].data_index, cs->linemap[i].offset};
            uint16_t k = j++;
            for (; k > 0 && t[k - 1].lineno > e.lineno; k--) t[k] = t[k - 1];
            t[k] = e;
        }
        cs->line_targets = t;
        cs->line_target_count = n;
    }
    for (i = n = 0; i < cs->labelmap_count; i++)
        if (cs->labelmap[i].offset != 0xFFFFFFFF) n++;
    if (n > 0) {
        BCLabelMap * l = (BCLabelMap *)BC_ALLOC((size_t)n * sizeof(BCLabelMap));
        if (!l) return -1;
        for (i = j = 0; i < cs->labelmap_count; i++)
            if (cs->labelmap[i].offset != 0xFFFFFFFF) l[j++] = cs->labelmap[i];
        cs->run_labels = l;
        cs->run_label_count = n;
    }
    return 0;
}

/* Each bridged statement in a SUB or FUNCTION, with the locals its text
 * names. A statement compiled more than once (the compiler went back over
 * it) is taken at its last place; one that did not stay is not there. */
static int bc_keep_bridge_sites(BCCompiler * cs) {
    uint16_t n = 0, nloc = 0;
    uint16_t names[VM_MAX_LOCALS];
    for (int k = cs->bsite_pending_count - 1; k >= 0; k--) {
        BCBridgePending * b = &cs->bsite_pending[k];
        uint8_t op = b->offset < cs->code_len ? cs->code[b->offset] : 0;
        if ((op < OP_BRIDGE_CMD || op > OP_BRIDGE_FUN_S) && op != OP_SHADOW) continue;
        int dup = 0;
        for (int j = k + 1; j < cs->bsite_pending_count && !dup; j++) dup = cs->bsite_pending[j].offset == b->offset;
        if (dup) {
            b->subfun = 0xFFFF; // (a later one stands for it)
            continue;
        }
        int c = bc_bridge_site_scan(cs, b->offset, b->subfun, names, VM_MAX_LOCALS);
        n++;
        if (c > 0) nloc = (uint16_t)(nloc + c);
    }
    if (n == 0) return 0;
    BCBridgeSite * sites = (BCBridgeSite *)BC_ALLOC((size_t)n * sizeof(BCBridgeSite));
    uint16_t * locals = nloc ? (uint16_t *)BC_ALLOC((size_t)nloc * sizeof(uint16_t)) : NULL;
    if (!sites || (nloc && !locals)) {
        if (sites) BC_FREE(sites);
        if (locals) BC_FREE(locals);
        return 0; // (every bridged statement is given all the locals)
    }
    uint16_t j = 0, at = 0;
    for (uint16_t k = 0; k < cs->bsite_pending_count; k++) {
        BCBridgePending * b = &cs->bsite_pending[k];
        uint8_t op = b->offset < cs->code_len ? cs->code[b->offset] : 0;
        if (b->subfun == 0xFFFF || ((op < OP_BRIDGE_CMD || op > OP_BRIDGE_FUN_S) && op != OP_SHADOW)) continue;
        int c = bc_bridge_site_scan(cs, b->offset, b->subfun, names, VM_MAX_LOCALS);
        BCBridgeSite e = {b->offset, at, c < 0 ? BC_BRIDGE_ALL_LOCALS : (uint16_t)c};
        if (c > 0) {
            memcpy(&locals[at], names, (size_t)c * sizeof(uint16_t));
            at = (uint16_t)(at + c);
        }
        uint16_t i = j++;
        for (; i > 0 && sites[i - 1].offset > e.offset; i--) sites[i] = sites[i - 1];
        sites[i] = e;
    }
    cs->bsites = sites;
    cs->bsite_count = j;
    cs->bsite_locals = locals;
    return 0;
}

/* Called as a bridged statement is emitted, at its first byte. */
void bc_note_bridge_site(BCCompiler * cs) {
    cs->bridges++;
    bc_note_text_site(cs);
}

/* Called as an op whose text the interpreter runs (a bridge, OP_SHADOW) is
 * emitted, at its first byte: in a SUB or FUNCTION, it is given the locals
 * its text names. */
void bc_note_text_site(BCCompiler * cs) {
    if (cs->current_subfun < 0 || cs->bsite_pending_count >= BC_MAX_BRIDGE_SITES) return; // (given all the locals)
    BCBridgePending * b = &cs->bsite_pending[cs->bsite_pending_count++];
    b->offset = (uint16_t)cs->code_len;
    b->subfun = (uint16_t)cs->current_subfun;
}

int bc_compiler_compact(BCCompiler * cs) {
    int ok = 1;
    /* 1. Free arrays only needed during compilation */
    if (cs->fixups) {
        BC_COMPILER_FREE(cs->fixups);
        cs->fixups = NULL;
    }
    if (cs->run_targets && bc_keep_run_targets(cs) != 0) ok = 0;
    if (cs->bsite_pending) {
        bc_keep_bridge_sites(cs);
        BC_COMPILER_FREE(cs->bsite_pending);
        cs->bsite_pending = NULL;
    }
    if (cs->linemap) {
        if (!cs->stmt_markers && cs->linemap_count > 0) {
            cs->line_starts = (uint16_t *)BC_ALLOC((size_t)cs->linemap_count * sizeof(uint16_t));
            if (cs->line_starts) {
                for (uint16_t i = 0; i < cs->linemap_count; i++)
                    cs->line_starts[i] = (uint16_t)cs->linemap[i].offset;
                cs->line_start_count = cs->linemap_count;
            }
        }
        BC_COMPILER_FREE(cs->linemap);
        cs->linemap = NULL;
    }
    if (cs->labelmap) {
        BC_COMPILER_FREE(cs->labelmap);
        cs->labelmap = NULL;
    }
    if (cs->nest_stack) {
        BC_COMPILER_FREE(cs->nest_stack);
        cs->nest_stack = NULL;
    }
    if (cs->locals) {
        BC_COMPILER_FREE(cs->locals);
        cs->locals = NULL;
    }

    /* 2. Shrink runtime arrays to actual size.
     *    Alloc new right-sized buffer, copy, free oversized original.
     *    If alloc fails, keep the original (still works, just wastes memory). */
#define COMPACT(field, count, type)                     \
    do {                                                \
        if (cs->field && (count) > 0) {                 \
            size_t sz = (size_t)(count) * sizeof(type); \
            type * p = (type *)BC_ALLOC(sz);            \
            if (p) {                                    \
                memcpy(p, cs->field, sz);               \
                BC_COMPILER_FREE(cs->field);            \
                cs->field = p;                          \
            } else if (bc_compile_owns(cs->field)) {    \
                ok = 0;                                 \
            }                                           \
        } else if (cs->field && (count) == 0) {         \
            BC_COMPILER_FREE(cs->field);                \
            cs->field = NULL;                           \
        }                                               \
    } while (0)

    /* Shrink code buffer from BC_MAX_CODE to actual code_len */
    if (cs->code && cs->code_len > 0) {
        uint8_t * p = (uint8_t *)BC_ALLOC(cs->code_len);
        if (p) {
            memcpy(p, cs->code, cs->code_len);
            BC_COMPILER_FREE(cs->code);
            cs->code = p;
        } else if (bc_compile_owns(cs->code)) {
            ok = 0;
        }
    }

    COMPACT(constants, cs->const_count, BCConstant);
    COMPACT(const_pool, cs->const_pool_len, uint8_t);
    COMPACT(slots, cs->slot_count, BCSlot);
    COMPACT(subfuns, cs->subfun_count, BCSubFun);
    COMPACT(subfun_locals_base, cs->subfun_count, uint16_t);
    COMPACT(local_meta, cs->local_meta_count, BCLocalMeta);
    COMPACT(data_pool, cs->data_count, BCDataItem);

#undef COMPACT
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/*  Compiler initialisation (reset state, arrays must be allocated)   */
/* ------------------------------------------------------------------ */

void bc_compiler_init(BCCompiler * cs) {
    cs->code_len = 0;
    cs->const_count = 0;
    cs->slot_count = 0;
    cs->next_hidden_slot = 0;
    cs->subfun_count = 0;
    if (cs->subfun_locals_base) memset(cs->subfun_locals_base, 0, BC_MAX_SUBFUNS * sizeof(uint16_t));
    cs->fixup_count = 0;
    cs->bsite_pending_count = 0;
    cs->bsite_count = 0;
    cs->linemap_count = 0;
    cs->lines_end = 0;
    cs->stmt_link = BC_NO_STMT_LINK;
    cs->stmt_markers = 0;
    cs->run_targets = 0;
    cs->labelmap_count = 0;
    cs->nest_depth = 0;
    cs->sub_first_label = UINT32_MAX;
    cs->current_subfun = -1;
    cs->current_line = 0;
    cs->default_type = T_NBR;
    cs->prog_default_type = T_NBR;
    cs->local_count = 0;
    cs->local_meta_count = 0;
    cs->data_count = 0;
    cs->error_line = 0;
    cs->error_msg[0] = '\0';
    cs->has_error = 0;
    cs->error_hard = 0;
    cs->cmp_end = UINT32_MAX;
    cs->shadow = 0;
    cs->shadow_impure = 0;
    cs->stmt_count = cs->stmt_bridged = cs->bridges = cs->bridge_line = 0;
    cs->bridge_why[0] = '\0';
}

/* ------------------------------------------------------------------ */
/*  Bytecode emission helpers                                         */
/* ------------------------------------------------------------------ */

void bc_emit_byte(BCCompiler * cs, uint8_t b) {
    if (cs->code_len >= BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    cs->code[cs->code_len++] = b;
}

void bc_emit_u16(BCCompiler * cs, uint16_t v) {
    if (cs->code_len + 2 > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, 2);
    cs->code_len += 2;
}

void bc_emit_i16(BCCompiler * cs, int16_t v) {
    if (cs->code_len + 2 > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, 2);
    cs->code_len += 2;
}

void bc_emit_u32(BCCompiler * cs, uint32_t v) {
    if (cs->code_len + 4 > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, 4);
    cs->code_len += 4;
}

void bc_emit_ptr(BCCompiler * cs, const void * ptr) {
    uintptr_t v = (uintptr_t)ptr;
    if (cs->code_len + (uint32_t)sizeof(v) > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, sizeof(v));
    cs->code_len += sizeof(v);
}

void bc_emit_i64(BCCompiler * cs, int64_t v) {
    if (cs->code_len + 8 > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, 8);
    cs->code_len += 8;
}

void bc_emit_f64(BCCompiler * cs, MMFLOAT v) {
    if (cs->code_len + (uint32_t)sizeof(MMFLOAT) > BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    memcpy(&cs->code[cs->code_len], &v, sizeof(MMFLOAT));
    cs->code_len += sizeof(MMFLOAT);
}

/* ------------------------------------------------------------------ */
/*  Bytecode patching helpers (write at an arbitrary address)          */
/* ------------------------------------------------------------------ */

void bc_patch_u16(BCCompiler * cs, uint32_t addr, uint16_t v) {
    if (addr + 2 > cs->code_len) {
        bc_set_error(cs, "Patch address %u out of range (code_len=%u)", addr, cs->code_len);
        return;
    }
    memcpy(&cs->code[addr], &v, 2);
}

void bc_patch_i16(BCCompiler * cs, uint32_t addr, int16_t v) {
    if (addr + 2 > cs->code_len) {
        bc_set_error(cs, "Patch address %u out of range (code_len=%u)", addr, cs->code_len);
        return;
    }
    memcpy(&cs->code[addr], &v, 2);
}

void bc_patch_u32(BCCompiler * cs, uint32_t addr, uint32_t v) {
    if (addr + 4 > cs->code_len) {
        bc_set_error(cs, "Patch address %u out of range (code_len=%u)", addr, cs->code_len);
        return;
    }
    memcpy(&cs->code[addr], &v, 4);
}

/* ------------------------------------------------------------------ */
/*  Variable slot management (global compile-time slots)              */
/* ------------------------------------------------------------------ */

/* A variable is known by its name without its type suffix, as the
 * interpreter stores it: X, X! and X% are one variable. name_len without the
 * suffix; *suffix is the suffix's type, 0 for none. */
int bc_name_base(const char * name, int name_len, uint8_t * suffix) {
    *suffix = name_len > 0 ? bc_type_from_suffix(name[name_len - 1]) : 0;
    return *suffix ? name_len - 1 : name_len;
}

/* name's first len characters in upper case, as the interpreter's errors name a variable */
static const char * bc_upper_name(char out[MAXVARLEN + 1], const char * name, int len) {
    if (len > MAXVARLEN) len = MAXVARLEN;
    for (int i = 0; i < len; i++) out[i] = (char)toupper((unsigned char)name[i]);
    out[len] = 0;
    return out;
}

static int bc_name_is(const char * known, const char * base, int base_len) {
    uint8_t suffix;
    return bc_name_base(known, (int)strlen(known), &suffix) == base_len && strncasecmp(known, base, base_len) == 0;
}

uint8_t bc_default_type(const BCCompiler * cs) {
    return cs->current_subfun >= 0 ? cs->prog_default_type : cs->default_type;
}

/* The interpreter's rule for a name that finds a variable (findvar): a
 * suffix must be the variable's type, and a bare name finds a variable of
 * the default type or one whose type was declared. */
static void bc_check_name_type(BCCompiler * cs, const char * name, int base_len, uint8_t suffix, uint8_t type,
                               uint8_t implied) {
    if (suffix ? type == suffix : (implied || type == bc_default_type(cs))) return;
    char up[MAXVARLEN + 1];
    bc_set_error(cs, "%s Different type already declared", bc_upper_name(up, name, base_len));
}

/* The global a name finds, whatever its type */
uint16_t bc_find_slot_any_type(BCCompiler * cs, const char * name, int name_len) {
    uint8_t suffix;
    int base_len = bc_name_base(name, name_len, &suffix);
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        if (bc_name_is(cs->slots[i].name, name, base_len)) {
            if (cs->current_subfun >= 0) cs->slots[i].sub_use = cs->code_len + 1; // (see bc_add_local)
            return i;
        }
    }
    return 0xFFFF;
}

uint16_t bc_find_slot(BCCompiler * cs, const char * name, int name_len) {
    uint16_t i = bc_find_slot_any_type(cs, name, name_len);
    if (i != 0xFFFF) {
        uint8_t suffix;
        int base_len = bc_name_base(name, name_len, &suffix);
        bc_check_name_type(cs, name, base_len, suffix, cs->slots[i].type, cs->slots[i].implied);
    }
    return i;
}

/* A variable cannot take a SUB's or FUNCTION's name (findvar), except the
 * value a FUNCTION returns, a local of its own name */
static int bc_name_is_subfun(BCCompiler * cs, const char * name, int name_len) {
    uint8_t suffix;
    int base_len = bc_name_base(name, name_len, &suffix);
    int sf = bc_find_subfun(cs, name, base_len);
    if (sf < 0 || sf == cs->current_subfun) return 0;
    char up[MAXVARLEN + 1];
    bc_set_error(cs, "A sub/fun has the same name: %s", bc_upper_name(up, name, base_len));
    return 1;
}

/* The main program's DIMs declare their globals before the SUBs and
 * FUNCTIONs are known: the first of them with a SUB's or FUNCTION's name is
 * the error the interpreter gives when that DIM runs. Returns its slot, or
 * -1. */
int bc_check_global_names(BCCompiler * cs) {
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        const char * n = cs->slots[i].name;
        if (n[0] == '#') continue; // (the compiler's own)
        if (bc_name_is_subfun(cs, n, (int)strlen(n))) return i;
    }
    return -1;
}

uint16_t bc_add_slot(BCCompiler * cs, const char * name, int name_len, uint8_t type, int is_array) {
    if (bc_name_is_subfun(cs, name, name_len)) return 0xFFFF;
    if (cs->slot_count >= BC_MAX_SLOTS) {
        bc_set_limit_error(cs, "Too many variable slots (max %d)", BC_MAX_SLOTS);
        return 0xFFFF;
    }
    uint16_t idx = cs->slot_count++;
    int copy_len = name_len;
    if (copy_len > MAXVARLEN) copy_len = MAXVARLEN;
    memcpy(cs->slots[idx].name, name, copy_len);
    cs->slots[idx].name[copy_len] = '\0';
    cs->slots[idx].type = type;
    cs->slots[idx].is_array = (uint8_t)is_array;
    cs->slots[idx].ndims = 0;
    memset(cs->slots[idx].dims, 0, sizeof(cs->slots[idx].dims));
    cs->slots[idx].struct_idx = -1;
    cs->slots[idx].sub_use = cs->current_subfun >= 0 ? cs->code_len + 1 : 0;
    cs->slots[idx].implied = 0;
    cs->slots[idx].dimmed = 0;
    cs->slots[idx].scalar_use = 0;
    return idx;
}

/* The global slot behind a STATIC: the interpreter's SUBNAME.VAR name, keeping
 * the type suffix when it fits. out holds MAXVARLEN + 1; returns the length. */
int bc_static_slot_name(const char * sub, const char * var, char * out) {
    int n = snprintf(out, MAXVARLEN + 1, "%s.%s", sub, var);
    return n > MAXVARLEN ? MAXVARLEN : n;
}

/* ------------------------------------------------------------------ */
/*  Local variable management (per SUB/FUNCTION scope)                */
/* ------------------------------------------------------------------ */

int bc_find_local_any_type(BCCompiler * cs, const char * name, int name_len) {
    uint8_t suffix;
    int base_len = bc_name_base(name, name_len, &suffix);
    for (int i = 0; i < (int)cs->local_count; i++)
        if (bc_name_is(cs->locals[i].name, name, base_len)) return i;
    return -1;
}

int bc_find_local(BCCompiler * cs, const char * name, int name_len) {
    int i = bc_find_local_any_type(cs, name, name_len);
    if (i >= 0) {
        uint8_t suffix;
        int base_len = bc_name_base(name, name_len, &suffix);
        bc_check_name_type(cs, name, base_len, suffix, cs->locals[i].type, cs->locals[i].implied);
    }
    return i;
}

/* A LOCAL or STATIC named like a global that this SUB has already used: the
 * interpreter finds the local from the moment it is made, so a use before it
 * that runs again afterwards (in a loop open here, or after a label or
 * numbered line, which a GOTO can reach) reads the local. The compiled use
 * keeps the global, so such a SUB cannot be compiled. */
static int bc_local_hides_used_global(BCCompiler * cs, const char * name, int name_len) {
    if (cs->current_subfun < 0) return 0;
    uint32_t entry = cs->subfuns[cs->current_subfun].entry_addr;
    uint8_t suffix;
    int base_len = bc_name_base(name, name_len, &suffix);
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        if (!bc_name_is(cs->slots[i].name, name, base_len)) continue;
        if (cs->slots[i].sub_use == 0 || cs->slots[i].sub_use - 1 < entry) return 0; // not used in this SUB
        uint32_t again = cs->sub_first_label;
        for (int d = 0; d < cs->nest_depth; d++)
            if ((cs->nest_stack[d].type == NEST_FOR || cs->nest_stack[d].type == NEST_DO) && cs->nest_stack[d].addr1 < again)
                again = cs->nest_stack[d].addr1;
        return cs->slots[i].sub_use - 1 >= again;
    }
    return 0;
}

int bc_add_local(BCCompiler * cs, const char * name, int name_len, uint8_t type, int is_array) {
    if (bc_local_hides_used_global(cs, name, name_len)) {
        bc_set_error(cs, "LOCAL %.*s hides used global", name_len, name);
        return -1;
    }
    if (name_len > 0 && name[0] != '#' && bc_name_is_subfun(cs, name, name_len)) return -1;
    if (name_len > 0 && name[0] != '#' && bc_find_local_any_type(cs, name, name_len) >= 0) {
        uint8_t suffix;
        char up[MAXVARLEN + 1];
        bc_set_error(cs, "%s Local variable already declared", bc_upper_name(up, name, bc_name_base(name, name_len, &suffix)));
        return -1;
    }
    if (cs->local_count >= BC_MAX_LOCALS) {
        bc_set_limit_error(cs, "Too many local variables (max %d)", BC_MAX_LOCALS);
        return -1;
    }
    int idx = (int)cs->local_count++;
    int copy_len = name_len;
    if (copy_len > MAXVARLEN) copy_len = MAXVARLEN;
    memcpy(cs->locals[idx].name, name, copy_len);
    cs->locals[idx].name[copy_len] = '\0';
    cs->locals[idx].type = type;
    cs->locals[idx].is_array = (uint8_t)is_array;
    cs->locals[idx].is_static = 0;
    cs->locals[idx].static_slot = 0;
    cs->locals[idx].implied = 0;
    return idx;
}

int bc_commit_locals(BCCompiler * cs, int sf_idx) {
    if (sf_idx < 0 || sf_idx >= (int)cs->subfun_count) {
        bc_set_error(cs, "Invalid SUB/FUNCTION local metadata");
        return -1;
    }
    if ((uint32_t)cs->local_meta_count + (uint32_t)cs->local_count > BC_MAX_LOCAL_META) {
        bc_set_limit_error(cs, "Too many local metadata entries (max %d)", BC_MAX_LOCAL_META);
        return -1;
    }
    cs->subfun_locals_base[sf_idx] = cs->local_meta_count;
    for (int i = 0; i < (int)cs->local_count; i++) {
        memcpy(&cs->local_meta[cs->local_meta_count + i], &cs->locals[i], sizeof(BCLocalMeta));
    }
    cs->local_meta_count += cs->local_count;
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Constant pool                                                     */
/* ------------------------------------------------------------------ */

uint16_t bc_add_constant_string(BCCompiler * cs, const uint8_t * data, int len) {
    /* Check for a duplicate first */
    for (uint16_t i = 0; i < cs->const_count; i++) {
        if (cs->constants[i].len == (uint16_t)len &&
            memcmp(BC_CONST_PTR(cs, &cs->constants[i]), data, len) == 0) {
            return i;
        }
    }

    if (cs->const_count >= BC_MAX_CONSTANTS) {
        bc_set_limit_error(cs, "Too many string constants (max %d)", BC_MAX_CONSTANTS);
        return 0xFFFF;
    }

    int copy_len = len;
    if (copy_len > STRINGSIZE - 1) copy_len = STRINGSIZE - 1;
    if (cs->const_pool_len + (uint32_t)copy_len + 1 > BC_MAX_CONST_BYTES) {
        bc_set_limit_error(cs, "String constant pool full (max %d bytes)", BC_MAX_CONST_BYTES);
        return 0xFFFF;
    }

    uint16_t idx = cs->const_count++;
    cs->constants[idx].off = cs->const_pool_len;
    memcpy(cs->const_pool + cs->const_pool_len, data, copy_len);
    cs->const_pool[cs->const_pool_len + copy_len] = '\0';
    cs->constants[idx].len = (uint16_t)copy_len;
    cs->const_pool_len += (uint32_t)copy_len + 1;
    return idx;
}

/* ------------------------------------------------------------------ */
/*  SUB/FUNCTION management                                           */
/* ------------------------------------------------------------------ */

int bc_find_subfun(BCCompiler * cs, const char * name, int name_len) {
    for (int i = 0; i < (int)cs->subfun_count; i++) {
        if ((int)strlen(cs->subfuns[i].name) == name_len &&
            strncasecmp(cs->subfuns[i].name, name, name_len) == 0) {
            return i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/*  Line map                                                          */
/* ------------------------------------------------------------------ */

int bc_add_linemap_entry(BCCompiler * cs, uint16_t lineno, uint32_t offset, int numbered) {
    if (numbered && cs->current_subfun >= 0 && offset < cs->sub_first_label) cs->sub_first_label = offset; // a GOTO target
    if (cs->linemap_count >= BC_MAX_LINEMAP) {
        bc_set_limit_error(cs, "Too many line map entries (max %d)", BC_MAX_LINEMAP);
        return -1;
    }
    BCLineMap * m = &cs->linemap[cs->linemap_count++];
    m->lineno = lineno;
    m->data_index = cs->data_count;
    m->numbered = (uint8_t)(numbered != 0);
    m->offset = offset;
    return 0;
}

/* The code of the line numbered lineno (the first, if two have the number),
 * or 0xFFFFFFFF. A line without a number is not a target. */
uint32_t bc_linemap_lookup(BCCompiler * cs, uint16_t lineno) {
    /* Linear search — linemap is in program order, not sorted by line number
     * (user-provided line numbers can appear in any order). */
    for (int i = 0; i < (int)cs->linemap_count; i++) {
        if (cs->linemap[i].numbered && cs->linemap[i].lineno == lineno) {
            return cs->linemap[i].offset;
        }
    }
    return 0xFFFFFFFF;
}

/* ------------------------------------------------------------------ */
/*  Label map (BASIC labels: `name:` at line start, GOTO/GOSUB target)*/
/* ------------------------------------------------------------------ */

static int bc_labelmap_index(const BCCompiler * cs, const char * name) {
    for (uint16_t i = 0; i < cs->labelmap_count; i++) {
        if (strcasecmp(cs->labelmap[i].name, name) == 0) return (int)i;
    }
    return -1;
}

int bc_add_labelmap_entry(BCCompiler * cs, const char * name, uint32_t offset) {
    if (bc_labelmap_index(cs, name) >= 0) {
        bc_set_error(cs, "Duplicate label '%s'", name);
        return -1;
    }
    if (cs->labelmap_count >= BC_MAX_LABELS) {
        bc_set_limit_error(cs, "Too many labels (max %d)", BC_MAX_LABELS);
        return -1;
    }
    BCLabelMap * L = &cs->labelmap[cs->labelmap_count];
    size_t n = strlen(name);
    if (n > BC_MAX_LABEL_NAME) n = BC_MAX_LABEL_NAME;
    memcpy(L->name, name, n);
    L->name[n] = '\0';
    L->offset = offset;
    L->data_index = cs->data_count; /* RESTORE <label> seeks here */
    cs->labelmap_count++;
    return 0;
}

uint32_t bc_labelmap_lookup(const BCCompiler * cs, const char * name) {
    int i = bc_labelmap_index(cs, name);
    return (i < 0) ? 0xFFFFFFFF : cs->labelmap[i].offset;
}

/* ------------------------------------------------------------------ */
/*  Nesting stack helpers                                             */
/* ------------------------------------------------------------------ */

void bc_nest_push(BCCompiler * cs, BCNestType type) {
    if (cs->nest_depth >= BC_MAX_NEST) {
        bc_set_limit_error(cs, "Nesting too deep (max %d)", BC_MAX_NEST);
        return;
    }
    BCNestEntry * e = &cs->nest_stack[cs->nest_depth];
    memset(e, 0, sizeof(*e));
    e->type = type;
    cs->nest_depth++;
}

BCNestEntry * bc_nest_top(BCCompiler * cs) {
    if (cs->nest_depth <= 0) return NULL;
    return &cs->nest_stack[cs->nest_depth - 1];
}

BCNestEntry * bc_nest_find(BCCompiler * cs, BCNestType type) {
    for (int i = cs->nest_depth - 1; i >= 0; i--) {
        if (cs->nest_stack[i].type == type) {
            return &cs->nest_stack[i];
        }
    }
    return NULL;
}

void bc_nest_pop(BCCompiler * cs) {
    if (cs->nest_depth <= 0) {
        bc_set_error(cs, "Nesting stack underflow");
        return;
    }
    cs->nest_depth--;
}

/* ------------------------------------------------------------------ */
/*  Fixup management                                                  */
/* ------------------------------------------------------------------ */

void bc_add_fixup_line(BCCompiler * cs, uint32_t patch_addr, int target_line,
                       uint8_t size, uint8_t is_relative) {
    if (cs->fixup_count >= BC_MAX_FIXUPS) {
        bc_set_limit_error(cs, "Too many fixups (max %d)", BC_MAX_FIXUPS);
        return;
    }
    BCFixup * f = &cs->fixups[cs->fixup_count++];
    f->patch_addr = patch_addr;
    f->target_line = target_line;
    f->target_label = -1;
    f->size = size;
    f->is_relative = is_relative;
    f->is_data_index = 0;
}

void bc_add_fixup_label(BCCompiler * cs, uint32_t patch_addr, const char * name,
                        uint8_t size, uint8_t is_relative) {
    if (cs->fixup_count >= BC_MAX_FIXUPS) {
        bc_set_limit_error(cs, "Too many fixups (max %d)", BC_MAX_FIXUPS);
        return;
    }
    /* Stash the label name in the labelmap as a placeholder offset
     * 0xFFFFFFFF if not yet defined; bc_resolve_fixups will use the
     * label_idx to look up the resolved offset. */
    int idx = bc_labelmap_index(cs, name);
    if (idx < 0) {
        if (cs->labelmap_count >= BC_MAX_LABELS) {
            bc_set_limit_error(cs, "Too many labels (max %d)", BC_MAX_LABELS);
            return;
        }
        idx = cs->labelmap_count++;
        BCLabelMap * L = &cs->labelmap[idx];
        size_t n = strlen(name);
        if (n > BC_MAX_LABEL_NAME) n = BC_MAX_LABEL_NAME;
        memcpy(L->name, name, n);
        L->name[n] = '\0';
        L->offset = 0xFFFFFFFF; /* unresolved */
        L->data_index = 0xFFFF;
    }
    BCFixup * f = &cs->fixups[cs->fixup_count++];
    f->patch_addr = patch_addr;
    f->target_line = -1;
    f->target_label = idx;
    f->size = size;
    f->is_relative = is_relative;
    f->is_data_index = 0;
}

void bc_add_fixup_label_data_index(BCCompiler * cs, uint32_t patch_addr, const char * name) {
    if (cs->fixup_count >= BC_MAX_FIXUPS) {
        bc_set_limit_error(cs, "Too many fixups (max %d)", BC_MAX_FIXUPS);
        return;
    }
    int idx = bc_labelmap_index(cs, name);
    if (idx < 0) {
        if (cs->labelmap_count >= BC_MAX_LABELS) {
            bc_set_limit_error(cs, "Too many labels (max %d)", BC_MAX_LABELS);
            return;
        }
        idx = cs->labelmap_count++;
        BCLabelMap * L = &cs->labelmap[idx];
        size_t n = strlen(name);
        if (n > BC_MAX_LABEL_NAME) n = BC_MAX_LABEL_NAME;
        memcpy(L->name, name, n);
        L->name[n] = '\0';
        L->offset = 0xFFFFFFFF;
        L->data_index = 0xFFFF;
    }
    BCFixup * f = &cs->fixups[cs->fixup_count++];
    f->patch_addr = patch_addr;
    f->target_line = -1;
    f->target_label = idx;
    f->size = 2;
    f->is_relative = 0;
    f->is_data_index = 1;
}

/* A jump to a line or label the program does not have is the interpreter's
 * error when it runs: the jump (a GOSUB too, so it pushes nothing) goes to
 * code after the program's end that raises it. Returns that code's offset,
 * or 0xFFFFFFFF if the jump is not one it can redirect. */
static uint32_t bc_missing_target(BCCompiler * cs, BCFixup * f) {
    if (f->size != 4 || f->is_relative || f->patch_addr == 0) return 0xFFFFFFFF;
    uint8_t * op = &cs->code[f->patch_addr - 1];
    if (*op != OP_JMP_ABS && *op != OP_GOSUB) return 0xFFFFFFFF;
    *op = OP_JMP_ABS;
    uint32_t at = cs->code_len;
    if (f->target_line >= 0) {
        bc_emit_byte(cs, OP_PUSH_INT);
        bc_emit_i64(cs, f->target_line);
        bc_emit_byte(cs, OP_TARGET);
        bc_emit_byte(cs, BC_TARGET_GOTO);
    } else {
        static const char msg[] = "Cannot find label";
        bc_emit_byte(cs, OP_PUSH_STR);
        bc_emit_u16(cs, bc_add_constant_string(cs, (const uint8_t *)msg, (int)sizeof(msg) - 1));
        bc_emit_byte(cs, OP_ERROR_S);
    }
    return at;
}

void bc_resolve_fixups(BCCompiler * cs) {
    for (uint16_t i = 0; i < cs->fixup_count; i++) {
        BCFixup * f = &cs->fixups[i];

        if (f->is_data_index) {
            if (f->target_label < 0 || f->target_label >= cs->labelmap_count) {
                bc_set_error(cs, "Bad fixup");
                return;
            }
            /* (0xFFFF for a label the program does not have:
             * OP_RESTORE_DATA raises the error) */
            bc_patch_u16(cs, f->patch_addr, cs->labelmap[f->target_label].data_index);
            continue;
        }

        uint32_t target;
        if (f->target_line >= 0) {
            target = bc_linemap_lookup(cs, (uint16_t)f->target_line);
            if (target == 0xFFFFFFFF) target = bc_missing_target(cs, f);
            if (target == 0xFFFFFFFF) {
                bc_set_error(cs, "Undefined line number %d", f->target_line);
                return;
            }
        } else if (f->target_label >= 0 && f->target_label < cs->labelmap_count) {
            target = cs->labelmap[f->target_label].offset;
            if (target == 0xFFFFFFFF) target = bc_missing_target(cs, f);
            if (target == 0xFFFFFFFF) {
                bc_set_error(cs, "Undefined label '%s'",
                             cs->labelmap[f->target_label].name);
                return;
            }
        } else {
            bc_set_error(cs, "Bad fixup");
            return;
        }

        if (f->is_relative) {
            int32_t offset = (int32_t)target - (int32_t)(f->patch_addr + f->size);
            if (f->size == 2) {
                if (offset < -32768 || offset > 32767) {
                    bc_set_error(cs, "Relative jump out of range (line %d)", f->target_line);
                    return;
                }
                bc_patch_i16(cs, f->patch_addr, (int16_t)offset);
            } else {
                bc_patch_u32(cs, f->patch_addr, (uint32_t)offset);
            }
        } else {
            if (f->size == 4) {
                bc_patch_u32(cs, f->patch_addr, target);
            } else {
                bc_patch_u16(cs, f->patch_addr, (uint16_t)target);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Variable emit helpers                                             */
/* ------------------------------------------------------------------ */

/* A name is a scalar or an array, never both ("Array dimensions", as the
 * interpreter's findvar says). */
void bc_slot_scalar_use(BCCompiler * cs, uint16_t slot) {
    if (slot >= cs->slot_count) return;
    if (cs->slots[slot].is_array) bc_set_error(cs, "Array dimensions");
    cs->slots[slot].scalar_use = 1;
}

void bc_slot_make_array(BCCompiler * cs, uint16_t slot) {
    if (slot >= cs->slot_count) return;
    if (cs->slots[slot].scalar_use) bc_set_error(cs, "Array dimensions");
    cs->slots[slot].is_array = 1;
}

void bc_emit_load_var(BCCompiler * cs, uint16_t slot, uint8_t type, int is_local) {
    if (is_local) {
        switch (type) {
        case T_INT:
            bc_emit_byte(cs, OP_LOAD_LOCAL_I);
            break;
        case T_NBR:
            bc_emit_byte(cs, OP_LOAD_LOCAL_F);
            break;
        case T_STR:
            bc_emit_byte(cs, OP_LOAD_LOCAL_S);
            break;
        default:
            if (type == T_STRUCT)
                bc_set_error(cs, "A whole structure as a value");
            else
                bc_set_error(cs, "Unknown type 0x%02X in load local", type);
            return;
        }
    } else {
        switch (type) {
        case T_INT:
            bc_emit_byte(cs, OP_LOAD_I);
            break;
        case T_NBR:
            bc_emit_byte(cs, OP_LOAD_F);
            break;
        case T_STR:
            bc_emit_byte(cs, OP_LOAD_S);
            break;
        default:
            if (type == T_STRUCT)
                bc_set_error(cs, "A whole structure as a value");
            else
                bc_set_error(cs, "Unknown type 0x%02X in load global", type);
            return;
        }
        bc_slot_scalar_use(cs, slot);
    }
    bc_emit_u16(cs, slot);
}

void bc_emit_store_var(BCCompiler * cs, uint16_t slot, uint8_t type, int is_local) {
    if (is_local) {
        switch (type) {
        case T_INT:
            bc_emit_byte(cs, OP_STORE_LOCAL_I);
            break;
        case T_NBR:
            bc_emit_byte(cs, OP_STORE_LOCAL_F);
            break;
        case T_STR:
            bc_emit_byte(cs, OP_STORE_LOCAL_S);
            break;
        default:
            if (type == T_STRUCT)
                bc_set_error(cs, "A whole structure as a value");
            else
                bc_set_error(cs, "Unknown type 0x%02X in store local", type);
            return;
        }
    } else {
        switch (type) {
        case T_INT:
            bc_emit_byte(cs, OP_STORE_I);
            break;
        case T_NBR:
            bc_emit_byte(cs, OP_STORE_F);
            break;
        case T_STR:
            bc_emit_byte(cs, OP_STORE_S);
            break;
        default:
            if (type == T_STRUCT)
                bc_set_error(cs, "A whole structure as a value");
            else
                bc_set_error(cs, "Unknown type 0x%02X in store global", type);
            return;
        }
        bc_slot_scalar_use(cs, slot);
    }
    bc_emit_u16(cs, slot);
}

/* ------------------------------------------------------------------ */
/*  bc_skip_var — skip past a variable reference in tokenized stream  */
/* ------------------------------------------------------------------ */

unsigned char * bc_skip_var(unsigned char * p) {
    /* Skip the name characters */
    if (!isnamestart(*p)) return p;
    while (isnamechar(*p)) p++;

    /* Skip optional type suffix */
    if (*p == '%' || *p == '!' || *p == '$') p++;

    /* If followed by '(' we have array indices — skip balanced parens */
    if (*p == '(') {
        int depth = 0;
        do {
            if (*p == '(') {
                depth++;
            } else if (*p == ')') {
                depth--;
            } else if (*p == '\0') {
                /* Unterminated — bail out to avoid runaway */
                break;
            }
            p++;
        } while (depth > 0);
    }

    return p;
}
