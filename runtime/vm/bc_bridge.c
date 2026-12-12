/*
 * bc_bridge.c — Bridge between bytecode VM and interpreter command/function handlers.
 *
 * When the VM encounters an OP_BRIDGE_CMD, it has pre-tokenized bytes
 * (produced by tokenise() at compile time). This module sets up the
 * interpreter's global state (cmdtoken, cmdline, nextstmt) and calls
 * the appropriate command handler, then syncs variables back.
 */

#include <stdio.h>
#include <string.h>
#include "MMBasic.h"
#include "Memory.h"
#include "bytecode.h"
#include "bc_alloc.h"
#include "bc_compile_option.h"
#include "MM_Misc.h"
#include "hal/hal_gui_controls.h"
#include "runtime/runtime.h"

/* ------------------------------------------------------------------ */
/*  Variable sync: VM globals <-> MMBasic variable table               */
/* ------------------------------------------------------------------ */

/*
 * Cached mapping from VM slot index -> variable number.
 * Built lazily on first bridge call and reused for the program's lifetime.
 * -1 means "not yet resolved".
 */
static int slot_to_vartbl[BC_MAX_SLOTS];
static int slot_map_initialized = 0;

/* Last VM source line that was active when a bridge call was entered.
 * The interpreter's error() reads this to report the BAS line that
 * caused the crash; CurrentLinePtr is otherwise meaningless inside a
 * bridge because ProgMemory points at a single tokenised buffer. */
extern void cmd_trace(void);
int bc_bridge_last_vm_line = 0;
/* The start of the bridged command being run, as tokens ending in a double
 * zero, and once listed for an error, as text. Empty in a bridged function. */
static unsigned char bridge_stmt[80];
static uint8_t bridge_stmt_listed;
extern unsigned char * llist(unsigned char * b, unsigned char * p);

static void bridge_note_stmt(const uint8_t * tok, uint16_t len) {
    size_t n = len < sizeof(bridge_stmt) - 2 ? len : sizeof(bridge_stmt) - 2;
    if (n) memcpy(bridge_stmt, tok, n);
    bridge_stmt[n] = 0;
    bridge_stmt[n + 1] = 0;
    bridge_stmt_listed = 0;
}

/* The bridged command being run, listed when an error reports it. */
const char * bc_bridge_last_stmt(void) {
    if (!bridge_stmt_listed) {
        unsigned char out[STRINGSIZE];
        llist(out, bridge_stmt);
        strncpy((char *)bridge_stmt, (char *)out, sizeof(bridge_stmt) - 1);
        bridge_stmt[sizeof(bridge_stmt) - 1] = 0;
        bridge_stmt_listed = 1;
    }
    return (const char *)bridge_stmt;
}

void bc_bridge_reset_sync(void) {
    memset(slot_to_vartbl, -1, sizeof(slot_to_vartbl));
    slot_map_initialized = 0;
}

/*
 * Sync VM globals -> MMBasic variable table (pre-bridge-call).
 * Creates MMBasic variables if they don't exist yet.
 */
/* Build the findvar action flags that register a VM-side slot in
 * the interpreter's variables with the correct type. Pass T_IMPLIED so findvar marks the
 * entry as "declared-without-suffix" — a later bare-name lookup from
 * inside a bridged command handler (e.g. getint(p="W") in cmd_save)
 * passes its type check against DefaultType | T_IMPLIED instead of
 * erroring with "Different type already declared".
 *
 * Mirrors how the interpreter itself stores DIM-As-type variables:
 * `Dim W As Integer` stores W with type = T_INT | T_IMPLIED. */
static int sync_find_action(uint8_t slot_type) {
    int base = V_FIND | T_IMPLIED;
    switch (slot_type) {
    case T_INT:
        return base | T_INT;
    case T_NBR:
        return base | T_NBR;
    case T_STR:
        return base | T_STR;
    default:
        return V_FIND;
    }
}

static int slot_name_len_checked(const char * name, int strip_type_suffix) {
    if (!name || !name[0] || !isnamestart((unsigned char)name[0])) return -1;

    int nlen = 0;
    while (nlen <= MAXVARLEN && name[nlen] != 0) nlen++;
    if (nlen <= 0 || nlen > MAXVARLEN) return -1;

    if (strip_type_suffix) {
        char suffix = name[nlen - 1];
        if (suffix == '$' || suffix == '%' || suffix == '!') nlen--;
    }

    return nlen;
}

static int slot_name_len_for_vartbl(const char * name) {
    return slot_name_len_checked(name, 1);
}

static int slot_vartbl_entry_matches(int vi, BCSlot * slot, int require_array) {
    if (vi < 0 || vi >= MAXVARS) return 0;
    if (TypeMask(slot->type) == 0) return 0;
    struct s_vartbl * v = VREC(vi);
    if (!v->name[0]) return 0;
    if ((v->type & T_BLOCKED) || TypeMask(v->type) != TypeMask(slot->type)) return 0;
    if (require_array && v->dims[0] == 0) return 0;
    if (!require_array && v->dims[0] != 0) return 0;

    int nlen = slot_name_len_for_vartbl(slot->name);
    if (nlen <= 0) return 0;
    if (strncasecmp((char *)v->name, slot->name, nlen) != 0) return 0;
    return (nlen >= MAXVARLEN || v->name[nlen] == 0);
}

static int sync_resolve_array_slot(uint16_t i, BCSlot * slot, unsigned char * namebuf, int nlen) {
    if (!slot_map_initialized ||
        !slot_vartbl_entry_matches(slot_to_vartbl[i], slot, 1)) {
        int action = sync_find_action(slot->type);
        namebuf[nlen] = '(';
        namebuf[nlen + 1] = ')';
        namebuf[nlen + 2] = 0;
        if (findvar(namebuf, action | V_EMPTY_OK | V_NOFIND_NULL) != NULL) {
            slot_to_vartbl[i] = g_VarIndex;
        } else {
            namebuf[nlen] = 0;
            findvar(namebuf, action);
            slot_to_vartbl[i] = g_VarIndex;
        }
    }
    return slot_to_vartbl[i];
}

/* A slot the VM keeps in an interpreter variable's record: a named scalar
 * number or string. */
static int bridge_scalar_slot(const BCSlot * slot) {
    if (slot->is_array || slot_name_len_checked(slot->name, 0) < 0) return 0;
    return slot->type == T_INT || slot->type == T_NBR || slot->type == T_STR;
}

/* The value in a variable's record, which a BCValue reads as it is. */
_Static_assert(sizeof(BCValue) == sizeof(union u_val), "a slot's value is a record's");
static inline BCValue * bridge_record_cell(struct s_vartbl * v) {
    return (BCValue *)(void *)&v->val;
}

/* Slot i is on the record of its variable, which is still there. */
static int bridge_slot_bound(BCVMState * vm, uint16_t i) {
    int vi = slot_to_vartbl[i];
    return vi >= 0 && vm->gref[i] == bridge_record_cell(VREC(vi)) &&
           slot_vartbl_entry_matches(vi, &vm->compiler->slots[i], 0);
}

/* The variable for global slot i, found by the name and type the program
 * gave it, and made when create is set and there is none, as the
 * interpreter makes a variable at its first use: -1 when there is none. A
 * name declared with a type (AS, DIM INTEGER, CONST) is found by its bare
 * name; any other by its name with the type's suffix, so the default type
 * at the moment does not matter, and is made without the suffix when the
 * program wrote none. */
static int bridge_find_var(BCVMState * vm, uint16_t i, int create) {
    BCSlot * slot = &vm->compiler->slots[i];
    int full = slot_name_len_checked(slot->name, 0);
    int nlen = slot_name_len_for_vartbl(slot->name);
    unsigned char namebuf[MAXVARLEN + 2];
    memcpy(namebuf, slot->name, nlen);
    int action = V_FIND | (create ? 0 : V_NOFIND_NULL);
    if (slot->implied || slot->is_const) {
        action |= T_IMPLIED | slot->type | (slot->is_const ? T_CONST : 0);
        namebuf[nlen] = 0;
    } else {
        namebuf[nlen] = slot->type == T_INT ? '%' : slot->type == T_STR ? '$'
                                                                        : '!';
        namebuf[nlen + 1] = 0;
    }
    unsigned gen = g_VarGen;
    if (findvar(namebuf, action) == NULL) return -1;
    if (g_VarGen != gen && full == nlen) VREC(g_VarIndex)->namelen &= ~NAMELEN_EXPLICIT; // as the program wrote it
    return g_VarIndex;
}

/* Slot i's value moves to cell, and so does each by-reference parameter
 * bound to where it was. */
static void bridge_move_slot(BCVMState * vm, uint16_t i, BCValue * cell) {
    BCValue * old = vm->gref[i];
    if (old == cell) return;
    for (int k = 0; k < VM_MAX_LOCALS; k++)
        if (vm->local_ref_val[k] == old) vm->local_ref_val[k] = cell;
    vm->gref[i] = cell;
}

/* Slot i onto variable vi's record. copy: the variable has just been made
 * for the value the VM gave the slot, which goes into it. The slot's own
 * string buffer stays until the VM ends: the operand stack may point at it. */
static void bridge_take_record(BCVMState * vm, uint16_t i, int vi, int copy) {
    BCSlot * slot = &vm->compiler->slots[i];
    struct s_vartbl * v = VREC(vi);
    BCValue * own = &vm->globals[i];
    if (slot->type == T_STR) {
        if (copy && vm->global_str_max[i]) v->size = vm->global_str_max[i];
        if (copy && own->s && v->val.s) Mstrcpy(v->val.s, own->s);
        vm->global_str_max[i] = (v->size < MAXSTRLEN) ? (uint8_t)v->size : 0;
    } else if (copy) {
        v->val.i = own->i; // (the eight bytes of an integer or a float)
    }
    /* a constant the compiler put in the code in place of its slot */
    if (slot->is_const && slot->type == T_INT) v->val.i = slot->const_ival;
    if (slot->is_const && slot->type == T_NBR) v->val.f = slot->const_fval;
    slot_to_vartbl[i] = vi;
    bridge_move_slot(vm, i, bridge_record_cell(v));
}

/* Slot i's variable has gone (ERASE, CLEAR): the slot is back on its own
 * cell, as a variable not yet made, until the VM uses it again. */
static void bridge_drop_record(BCVMState * vm, uint16_t i) {
    BCValue * own = &vm->globals[i];
    if (vm->compiler->slots[i].type == T_STR) {
        if (own->s) own->s[0] = 0;
    } else {
        own->i = 0;
    }
    vm->global_valid[i] = 0;
    vm->global_str_max[i] = 0;
    slot_to_vartbl[i] = -1;
    bridge_move_slot(vm, i, own);
}

/* Each scalar global onto its variable's record where there is one; the
 * others wait on their own cells (vm->unbound). */
static void bridge_bind_scalars(BCVMState * vm) {
    BCCompiler * cs = vm->compiler;
    vm->unbound_count = 0;
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        if (!bridge_scalar_slot(&cs->slots[i]) || bridge_slot_bound(vm, i)) continue;
        int vi = bridge_find_var(vm, i, 0);
        if (vi >= 0) {
            bridge_take_record(vm, i, vi, 0);
        } else {
            if (vm->gref[i] != &vm->globals[i]) bridge_drop_record(vm, i);
            vm->unbound[vm->unbound_count++] = i;
        }
    }
}

/* The variables for the waiting slots the VM has used, made with the
 * values it gave them. */
static void bridge_make_used(BCVMState * vm) {
    uint16_t kept = 0;
    for (uint16_t k = 0; k < vm->unbound_count; k++) {
        uint16_t i = vm->unbound[k];
        if (bridge_slot_bound(vm, i)) continue;
        if (!vm->global_valid[i]) {
            vm->unbound[kept++] = i;
            continue;
        }
        bridge_take_record(vm, i, bridge_find_var(vm, i, 1), 1);
    }
    vm->unbound_count = kept;
}

/* Gives the interpreter the global arrays the VM has dimensioned: each
 * one's variable points at the VM's data. */
static void bridge_alias_arrays(BCVMState * vm) {
    BCCompiler * cs = vm->compiler;
    vm->arrays_dirty = 0;
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        BCSlot * slot = &cs->slots[i];
        int nlen = slot_name_len_checked(slot->name, 0);
        if (nlen < 0) continue;
        if (!slot->is_array) continue;
        if (!vm->arrays[i].data) continue;

        unsigned char namebuf[MAXVARLEN + 4];
        memcpy(namebuf, slot->name, nlen);
        namebuf[nlen] = 0;

        BCArray * arr = &vm->arrays[i];
        sync_resolve_array_slot(i, slot, namebuf, nlen);
        struct s_vartbl * v = VREC(slot_to_vartbl[i]);
        for (int d = 0; d < MAXDIM; d++) {
            v->dims[d] = (d < arr->ndims) ? arr->dims[d] : 0;
        }

        if (slot->type == T_INT) {
            v->val.ia = (int64_t *)arr->data;
        } else if (slot->type == T_NBR) {
            v->val.fa = (MMFLOAT *)arr->data;
        } else if (slot->type == T_STR) {
            v->val.s = (unsigned char *)arr->data;
            v->size = (unsigned char)(bc_array_str_stride(arr) - 1);
        }
    }

    slot_map_initialized = 1;
}

/* Takes the arrays and structures the interpreter has made, changed or
 * erased into the VM. */
static void bridge_adopt(BCVMState * vm) {
    BCCompiler * cs = vm->compiler;
    /* First-time adoption for bridged array DIMs.  When a DIM allocates
     * a non-struct sized array via the bridge (forced by
     * fe->uses_struct_extract_insert or, for string arrays, by the
     * always-bridge rule), vm->arrays[i].data starts NULL.  Walk
     * the interpreter's variables directly, look up by suffix-stripped name, and adopt
     * the pointer so subsequent OP_LOAD/STORE_ARR_* opcodes see the
     * contiguous buffer the interpreter owns.
     *
     * Since VM string arrays now use the interpreter's contiguous layout
     * (STRINGSIZE per element), T_STR is included in this pass. */
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        BCSlot * slot = &cs->slots[i];
        int nlen = slot_name_len_checked(slot->name, 1);
        if (nlen < 0) continue;
        if (!slot->is_array) continue;
        if (vm->arrays[i].data) continue;
        if (slot->type == T_STRUCT) continue;

        /* Strip trailing type suffix — the interpreter stores names without it. */
        int vi = -1;
        for (int gv = 0; gv < MAXVARS; gv++) {
            if (VREC(gv)->name[0] == 0) continue;
            if ((VREC(gv)->type & slot->type) == 0) continue;
            if (VREC(gv)->dims[0] == 0) continue;
            if (strncasecmp((char *)VREC(gv)->name, slot->name, nlen) != 0) continue;
            if (nlen < MAXVARLEN && VREC(gv)->name[nlen] != 0) continue;
            vi = gv;
            break;
        }
        if (vi < 0) continue;

        struct s_vartbl * v = VREC(vi);
        void * ptr = (slot->type == T_INT) ? (void *)v->val.ia : (slot->type == T_NBR) ? (void *)v->val.fa
                                                             : (slot->type == T_STR)   ? (void *)v->val.s
                                                                                       : NULL;
        if (!ptr) continue;

        slot_to_vartbl[i] = vi;
        BCArray * arr = &vm->arrays[i];
        arr->data = (BCValue *)ptr;
        arr->data_external = 1;
        if (slot->type == T_STR) arr->str_stride = (uint16_t)(v->size + 1);

        int ndims = 0;
        uint32_t total = 1;
        for (int d = 0; d < MAXDIM; d++) {
            int sz = v->dims[d];
            arr->dims[d] = sz;
            if (sz > 0) {
                total *= (uint32_t)(sz + 1 - g_OptionBase);
                ndims = d + 1;
            }
        }
        arr->ndims = (uint8_t)ndims;
        arr->total_elements = total;
    }

    /* Array rebinding pass.
     *
     * The pre-bridge sync (bridge_alias_arrays) aliases VREC(vi)->val.ia/fa/s
     * to vm->arrays[i].data, which works for every bridged command that
     * mutates array contents in place.  REDIM (and any future command that
     * reallocates an array's backing buffer) breaks that contract: the
     * interpreter frees the old buffer, allocates a new one in the interpreter's variables,
     * and may shuffle the variable's slot index (redim_erase_var clears
     * the original slot).  After the bridge returns we re-resolve the
     * vartbl entry by name, detect a changed pointer, and adopt it into
     * vm->arrays[i] so subsequent OP_LOAD_ARR_* / OP_STORE_ARR_* opcodes
     * read the fresh buffer.  The adopted buffer is owned by the interpreter's variables, so
     * we flag it data_external = 1 to prevent bc_array_release from
     * bc_free-ing interpreter-owned memory at program teardown. */
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        BCSlot * slot = &cs->slots[i];
        int nlen = slot_name_len_checked(slot->name, 0);
        if (nlen < 0) continue;
        if (!vm->arrays[i].data) continue;
        if (slot->type == T_STRUCT) continue; // struct rebinding pass handles these

        unsigned char namebuf[MAXVARLEN + 4];
        memcpy(namebuf, slot->name, nlen);

        int action = sync_find_action(slot->type);
        namebuf[nlen] = '(';
        namebuf[nlen + 1] = ')';
        namebuf[nlen + 2] = 0;
        void * vp = findvar(namebuf, action | V_EMPTY_OK | V_NOFIND_NULL);
        if (vp == NULL) {
            namebuf[nlen] = 0;
            vp = findvar(namebuf, action | V_NOFIND_NULL);
        }
        if (vp == NULL) {
            /* ERASE or CLEAR freed it: the VM no longer has the array */
            BCArray * gone = &vm->arrays[i];
            gone->data = NULL;
            gone->data_external = 0;
            gone->ndims = 0;
            gone->total_elements = 0;
            continue;
        }
        slot_to_vartbl[i] = g_VarIndex;

        struct s_vartbl * v = VREC(slot_to_vartbl[i]);
        void * new_ptr = (slot->type == T_INT) ? (void *)v->val.ia : (slot->type == T_NBR) ? (void *)v->val.fa
                                                                                           : (void *)v->val.s;

        BCArray * arr = &vm->arrays[i];

        /* Refresh dims and total_elements from the interpreter's view —
         * always, not just on pointer change. REDIM can return the same
         * pointer when the heap allocator reuses the freed slot (small
         * programs hit this on nearly-empty heaps). Skipping the refresh
         * on the pointer-unchanged fast path would leave stale dims and
         * the bounds check rejects the newly-valid REDIM'd index. */
        if (new_ptr != arr->data) {
            arr->data = (BCValue *)new_ptr;
            arr->data_external = 1;
        }
        if (slot->type == T_STR && arr->data_external) arr->str_stride = (uint16_t)(v->size + 1);

        int ndims = 0;
        uint32_t total = 1;
        for (int d = 0; d < MAXDIM; d++) {
            int size = v->dims[d];
            arr->dims[d] = size;
            if (size > 0) {
                total *= (uint32_t)(size + 1 - g_OptionBase); /* OPTION BASE..N, matches OP_DIM_ARR_* */
                ndims = d + 1;
            }
        }
        arr->ndims = (uint8_t)ndims;
        arr->total_elements = total;
    }

    /* Struct rebinding pass — resolve T_STRUCT slots by name (possibly for the
     * first time after cmd_dim allocates them) and cache val.s into
     * vm->arrays[i].data so the field-access opcodes can reach the buffer
     * without re-calling findvar on every access.  Array dims also flow back
     * so multi-dim element indexing can use vm->arrays[i].dims. */
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        BCSlot * slot = &cs->slots[i];
        int nlen = slot_name_len_checked(slot->name, 0);
        if (nlen < 0) continue;
        if (slot->type != T_STRUCT) continue;

        int vi = -1;
        for (int gv = 0; gv < MAXVARS; gv++) {
            if (VREC(gv)->name[0] == 0) continue;
            if ((VREC(gv)->type & T_STRUCT) == 0) continue;
            if (strncasecmp((char *)VREC(gv)->name, slot->name, nlen) != 0) continue;
            if (nlen < MAXVARLEN && VREC(gv)->name[nlen] != 0) continue;
            vi = gv;
            break;
        }
        if (vi < 0) continue;
        slot_to_vartbl[i] = vi;

        struct s_vartbl * v = VREC(vi);
        if (v->val.s == NULL) continue;

        if (slot->is_array && v->dims[0] != 0) {
            int nd = 0;
            for (int d = 0; d < MAXDIM && v->dims[d] != 0; d++) nd++;
            vm->arrays[i].ndims = (uint8_t)nd;
            for (int d = 0; d < MAXDIM; d++) {
                vm->arrays[i].dims[d] = v->dims[d];
            }
        }

        if (vm->arrays[i].data == (BCValue *)v->val.s) continue; // unchanged
        vm->arrays[i].data = (BCValue *)v->val.s;
        vm->arrays[i].data_external = 1;
    }
}

/* Before a bridged statement: the variables the VM has begun to use and the
 * arrays it has dimensioned since the last one. */
static void bridge_before(BCVMState * vm) {
    if (!vm->unbound_count && !vm->arrays_dirty) return;
    const int current = vm->var_gen == g_VarGen;
    if (vm->unbound_count) bridge_make_used(vm);
    if (vm->arrays_dirty) bridge_alias_arrays(vm);
    if (current) vm->var_gen = g_VarGen; // (the records made for them)
}

/* After one: when a global's record came or went, each slot finds its
 * variable again. */
static void bridge_after(BCVMState * vm) {
    if (vm->var_gen == g_VarGen) return;
    bridge_bind_scalars(vm);
    bridge_adopt(vm);
    vm->var_gen = g_VarGen;
}

/* Hands the VM's globals to the interpreter when its program stops or
 * ends, so the prompt and CHAIN see them as after the interpreter's own
 * run. The arrays become the interpreter's. Quietly does what it can when
 * the variable table fills. */
void bc_bridge_publish(BCVMState * vm) {
    BCCompiler * cs = vm->compiler;
    if (!cs) return;
    jmp_buf saved_err_next;
    char saved_msg[MAXERRMSG];
    const int saved_skip = OptionErrorSkip, saved_errno = MMerrno, saved_explicit = OptionExplicit;
    memcpy(saved_msg, MMErrMsg, sizeof(saved_msg));
    memcpy(saved_err_next, ErrNext, sizeof(jmp_buf));
    OptionErrorSkip = -1;
    OptionExplicit = false;
    if (setjmp(ErrNext) == 0) {
        bridge_make_used(vm);
        bridge_alias_arrays(vm);
    }
    memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));
    OptionErrorSkip = saved_skip;
    OptionExplicit = saved_explicit;
    MMerrno = saved_errno;
    memcpy(MMErrMsg, saved_msg, sizeof(saved_msg));
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        BCArray * arr = &vm->arrays[i];
        if (!cs->slots[i].is_array || !arr->data || arr->data_external) continue;
        int vi = slot_to_vartbl[i];
        if (vi >= 0 && vi < MAXVARS && VREC(vi)->val.s == (unsigned char *)arr->data)
            arr->data_external = 1;
    }
}

/* Binds a VM about to run to the interpreter's variables: its scalars to
 * the records there, and the arrays and structures there into it. The
 * program CHAIN started keeps the variables it finds, and the one CONTINUE
 * goes on with sees what was changed at the prompt. */
void bc_bridge_bind(BCVMState * vm) {
    if (!vm->compiler) return;
    const int saved_explicit = OptionExplicit;
    OptionExplicit = false;
    bridge_bind_scalars(vm);
    slot_map_initialized = 1;
    bridge_adopt(vm);
    OptionExplicit = saved_explicit;
    vm->var_gen = g_VarGen;
}

/* STATIC s$ LENGTH n: the variable's length too. */
void bc_bridge_global_length(BCVMState * vm, uint16_t slot, int length) {
    if (bridge_slot_bound(vm, slot)) VREC(slot_to_vartbl[slot])->size = (unsigned char)length;
}

int bc_bridge_interrupt_target(BCVMState * vm, unsigned char * intaddr, uint8_t ** code, const uint8_t ** name,
                               int * name_len) {
    const BCCompiler * cs = vm->compiler;
    *code = NULL;
    if (commandtbl_is_cmd(intaddr) && ((intaddr[0] & 0x7f) | ((intaddr[1] & 0x7f) << 7)) == cmdSUB) {
        const unsigned char * n = intaddr + 2; // the SUB's name follows its token
        int len = 0;
        while (len < MAXVARLEN && isnamechar(n[len])) len++;
        *name = n;
        *name_len = len;
        for (int i = 0; i < cs->subfun_count; i++)
            if (cs->subfuns[i].return_type == 0 && strncasecmp(cs->subfuns[i].name, (const char *)n, len) == 0 &&
                cs->subfuns[i].name[len] == 0)
                return i;
        return -1;
    }
    /* the start of a line: its number, its label or both */
    const unsigned char * p = intaddr;
    int nbr = -1;
    if (*p == T_NEWLINE) p++;
    if (*p == T_LINENBR) {
        nbr = (p[1] << 8) | p[2];
        p += 3;
    }
    if (*p == T_LABEL) {
        int len = p[1];
        for (uint16_t i = 0; i < cs->run_label_count; i++)
            if (strncasecmp(cs->run_labels[i].name, (const char *)p + 2, len) == 0 && cs->run_labels[i].name[len] == 0) {
                *code = vm->bytecode + cs->run_labels[i].offset;
                return -1;
            }
    }
    for (uint16_t i = 0; nbr >= 0 && i < cs->line_target_count; i++)
        if (cs->line_targets[i].lineno == nbr) {
            *code = vm->bytecode + cs->line_targets[i].offset;
            break;
        }
    return -1;
}

void bc_bridge_interrupt_begin(BCVMState * vm, uint8_t * resume, const uint8_t * name, int name_len) {
    InterruptReturn = resume;
    mmbasic_runtime_interrupt_save_error_state(&vm->int_save_skip, vm->int_save_msg, sizeof(vm->int_save_msg),
                                               &vm->int_save_errno, &OptionErrorSkip, MMErrMsg, &MMerrno);
    if (name_len) memcpy(CurrentInterruptName, name, name_len);
    CurrentInterruptName[name_len] = 0;
}

void bc_bridge_interrupt_end(BCVMState * vm) {
    InterruptReturn = NULL;
    IntSignal(); // scan once more: another interrupt may be due, or a level one still true
    g_TempMemoryIsChanged = true;
    CurrentInterruptName[0] = 0;
    hal_gui_controls_post_irq_redraw();
    mmbasic_runtime_interrupt_restore_error_state(vm->int_save_skip, vm->int_save_msg, vm->int_save_errno,
                                                  &OptionErrorSkip, MMErrMsg, &MMerrno);
    /* the interpreter adds one for its IRETURN statement, which counts against
     * ON ERROR SKIP; no statement ends the VM's interrupt */
    OptionErrorSkip = vm->int_save_skip;
}

/* The storage behind a local slot: the slot itself, or the caller's cell
 * when the slot is a by-reference parameter. */
static BCValue * bridge_local_cell(BCVMState * vm, int slot, uint8_t ** type_out) {
    if (vm->local_ref_val[slot]) {
        if (type_out) *type_out = vm->local_ref_typ[slot];
        return vm->local_ref_val[slot];
    }
    if (type_out) *type_out = &vm->local_types[slot];
    return &vm->locals[slot];
}

/* The interpreter's variable for a STATIC's SUBNAME.VAR global slot, created
 * when the VM has not given it a value yet; -1 for an array not yet
 * dimensioned. */
static int bridge_static_global(BCVMState * vm, BCSubFun * sf, BCLocalMeta * meta) {
    BCCompiler * cs = vm->compiler;
    char sname[MAXVARLEN + 1];
    int slen = bc_static_slot_name(sf->name, meta->name, sname);
    uint16_t g = bc_find_slot(cs, sname, slen);
    if (g == 0xFFFF) return -1;
    BCSlot * slot = &cs->slots[g];
    int nlen = slot_name_len_checked(slot->name, 0);
    if (nlen < 0) return -1;
    unsigned char namebuf[MAXVARLEN + 4];
    memcpy(namebuf, slot->name, nlen);
    namebuf[nlen] = 0;
    if (slot->is_array) {
        if (!vm->arrays[g].data) return -1;
        return sync_resolve_array_slot(g, slot, namebuf, nlen);
    }
    if (!bridge_slot_bound(vm, g)) bridge_take_record(vm, g, bridge_find_var(vm, g, 1), 1);
    return slot_to_vartbl[g];
}

/* The locals the bridged statement whose operands start at tok names, from
 * the table the compiler made: *list and the count, or -1 for all of them
 * (a statement not in the table: one outside a SUB's own code). */
static int bridge_site_locals(BCVMState * vm, const uint8_t * tok, int header, const uint16_t ** list) {
    const BCCompiler * cs = vm->compiler;
    if (!cs->bsite_count || tok < vm->bytecode + header || tok >= vm->bytecode + vm->bytecode_len) return -1;
    uint32_t off = (uint32_t)(tok - vm->bytecode) - (uint32_t)header;
    int lo = 0, hi = cs->bsite_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const BCBridgeSite * b = &cs->bsites[mid];
        if (b->offset == off) {
            if (b->count == BC_BRIDGE_ALL_LOCALS) return -1;
            *list = cs->bsite_locals ? &cs->bsite_locals[b->first] : NULL;
            return b->count;
        }
        if (b->offset < off)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/*
 * Sync VM locals -> MMBasic local variables (pre-bridge-call): those the
 * statement names (count of them in list), or all of them (count -1).
 * Returns the local scope level (for ClearVars cleanup).
 */
static int sync_vm_locals_to_mmbasic(BCVMState * vm, int * local_map, const uint16_t * list, int count) {
    BCCompiler * cs = vm->compiler;
    if (!cs || vm->csp <= 0) return 0;

    BCCallFrame * cf = &vm->call_stack[vm->csp - 1];
    if (cf->subfun_idx >= cs->subfun_count) return 0;

    BCSubFun * sf = &cs->subfuns[cf->subfun_idx];
    uint16_t locals_base = cs->subfun_locals_base[cf->subfun_idx];
    if (sf->nlocals == 0) return 0;

    g_LocalIndex++;
    for (int i = 0; i < VM_MAX_LOCALS; i++) local_map[i] = -1;

    const int n = count < 0 ? sf->nlocals : count;
    for (int k = 0; k < n; k++) {
        uint16_t i = count < 0 ? (uint16_t)k : list[k];
        int slot = vm->frame_base + i;
        if (slot < 0 || slot >= VM_MAX_LOCALS) continue;

        BCLocalMeta * meta = &cs->local_meta[locals_base + i];
        int nlen = slot_name_len_checked(meta->name, 0);
        if (nlen < 0) continue;

        unsigned char namebuf[MAXVARLEN + 4];
        memcpy(namebuf, meta->name, nlen);
        namebuf[nlen] = 0;

        /* a name without a suffix has the type it was declared AS: findvar
         * takes the type from the action only with T_IMPLIED */
        const char last = nlen > 0 ? meta->name[nlen - 1] : 0;
        const int suffixed = last == '%' || last == '!' || last == '$';
        int action = V_FIND | V_DIM_VAR | V_LOCAL | V_EMPTY_OK | meta->type | (suffixed ? 0 : T_IMPLIED);
        if (sf->return_type != 0 && i == 0) {
            action |= V_FUNCT;
        }

        if (meta->is_static) {
            /* a pointer to the SUBNAME.VAR global, as the interpreter's
             * STATIC binds it */
            int gi = bridge_static_global(vm, sf, meta);
            if (gi < 0) continue;
            if (meta->is_array) {
                namebuf[nlen] = '(';
                namebuf[nlen + 1] = ')';
                namebuf[nlen + 2] = 0;
            }
            findvar(namebuf, action);
            struct s_vartbl * v = VREC(g_VarIndex);
            struct s_vartbl * gv = VREC(gi);
            if (meta->is_array || meta->type == T_STR) {
                if (!meta->is_array && !VAR_INLINE_STR(v)) FreeMemorySafe((void **)&v->val.s);
                v->val.s = gv->val.s;
            } else {
                v->val.ia = &gv->val.i;
            }
            v->type = gv->type | T_PTR;
            v->size = gv->size;
            for (int d = 0; d < MAXDIM; d++) v->dims[d] = gv->dims[d];
            continue;
        }

        if (meta->is_array) {
            BCArray * arr = &vm->local_arrays[slot];
            namebuf[nlen] = '(';
            namebuf[nlen + 1] = ')';
            namebuf[nlen + 2] = 0;
            findvar(namebuf, action);
            local_map[slot] = g_VarIndex;
            if (meta->type == T_STR) VREC(g_VarIndex)->size = (unsigned char)(bc_array_str_stride(arr) - 1);

            if (arr->data) {
                struct s_vartbl * v = VREC(g_VarIndex);
                for (int d = 0; d < MAXDIM; d++) {
                    v->dims[d] = (d < arr->ndims) ? arr->dims[d] : 0;
                }
                if (meta->type == T_INT)
                    v->val.ia = (int64_t *)arr->data;
                else if (meta->type == T_NBR)
                    v->val.fa = (MMFLOAT *)arr->data;
                else if (meta->type == T_STR)
                    v->val.s = (unsigned char *)arr->data;
                /* the VM frame owns the data: a pointer variable, as the
                 * interpreter binds an array argument, so clearing the
                 * bridge locals leaves it alone */
                v->type |= T_PTR;
            }
            continue;
        }

        findvar(namebuf, action);
        local_map[slot] = g_VarIndex;
        struct s_vartbl * v = VREC(g_VarIndex);
        if (meta->type == T_STR && vm->local_str_max[slot]) v->size = vm->local_str_max[slot];
        BCValue * cell = bridge_local_cell(vm, slot, NULL);
        if (vm->local_ref_val[slot]) {
            /* A by-reference parameter becomes a pointer variable, as the
             * interpreter binds one: writes go straight to the caller's
             * storage (a global's is its record), so nothing is copied back
             * afterwards. */
            if (meta->type == T_STR) {
                if (v->val.s && !(v->type & T_PTR) && !VAR_INLINE_STR(v)) FreeMemorySafe((void **)&v->val.s);
                if (!cell->s) {
                    cell->s = BC_ALLOC(STRINGSIZE);
                    if (!cell->s) error("Not enough memory");
                    cell->s[0] = 0;
                }
                v->val.s = cell->s;
            } else {
                v->val.s = (unsigned char *)cell;
            }
            v->type |= T_PTR;
            local_map[slot] = -1;
            continue;
        }
        if (meta->type == T_INT) {
            v->val.i = cell->i;
        } else if (meta->type == T_NBR) {
            v->val.f = cell->f;
        } else if (meta->type == T_STR && cell->s && v->val.s) {
            /* into the variable's own buffer, which clearing the bridge
             * locals frees */
            Mstrcpy(v->val.s, cell->s);
        }
    }

    return g_LocalIndex;
}

/*
 * Sync MMBasic locals -> VM locals (post-bridge-call).
 */
static void sync_mmbasic_locals_to_vm(BCVMState * vm, const int * local_map) {
    BCCompiler * cs = vm->compiler;
    if (!cs || vm->csp <= 0) return;

    BCCallFrame * cf = &vm->call_stack[vm->csp - 1];
    if (cf->subfun_idx >= cs->subfun_count) return;

    BCSubFun * sf = &cs->subfuns[cf->subfun_idx];
    uint16_t locals_base = cs->subfun_locals_base[cf->subfun_idx];
    for (uint16_t i = 0; i < sf->nlocals; i++) {
        int slot = vm->frame_base + i;
        if (slot < 0 || slot >= VM_MAX_LOCALS) continue;
        if (local_map[slot] < 0) continue;

        BCLocalMeta * meta = &cs->local_meta[locals_base + i];
        if (meta->is_array) continue;

        struct s_vartbl * v = VREC(local_map[slot]);
        uint8_t * type;
        BCValue * cell = bridge_local_cell(vm, slot, &type);
        *type = meta->type;
        if (meta->type == T_INT) {
            cell->i = v->val.i;
        } else if (meta->type == T_NBR) {
            cell->f = v->val.f;
        } else if (meta->type == T_STR && v->val.s) {
            /* The local owns its buffer and frees it when the frame ends, so
             * the value is copied into it, never pointed at shared storage. */
            if (!cell->s) {
                cell->s = BC_ALLOC(STRINGSIZE);
                if (!cell->s) error("Not enough memory");
            }
            Mstrcpy(cell->s, v->val.s);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Bridge dispatch                                                    */
/* ------------------------------------------------------------------ */

/*
 * Decode a 2-byte command token to get the commandtbl index.
 */
static inline int bridge_decode_cmd(const uint8_t * p) {
    return (p[0] & 0x7f) | ((p[1] & 0x7f) << 7);
}

/*
 * bc_bridge_call_cmd — Execute a bridged command.
 *
 * tok points to the tokenized bytes (command token + args).
 * len is the total length of the tokenized data.
 *
 * The tokenized form starts with a 2-byte command token, followed by
 * the tokenized arguments, terminated by 0x00.
 */
void bc_bridge_call_cmd(BCVMState * vm, const uint8_t * tok, uint16_t len) {
    if (len < 2) return;

    /* Copy tokenized bytes to temp memory — command handlers may modify
     * the buffer during parsing. */
    unsigned char * buf = GetTempMemory(len + 1);
    memcpy(buf, tok, len);
    buf[len] = 0;

    /* Classify the first two bytes the same way the interpreter's ExecuteProgram
     * line-loop does: two token bytes that name a command dispatch via
     * commandtbl; otherwise try FindSubFun for a user-defined SUB call. */
    int is_cmd = commandtbl_is_cmd(buf);

    /* Save interpreter context */
    int saved_cmdtoken = cmdtoken;
    unsigned char * saved_cmdline = cmdline;
    unsigned char * saved_nextstmt = nextstmt;
    unsigned char * saved_current_line = CurrentLinePtr;
    int saved_local_index = g_LocalIndex;
    jmp_buf saved_err_next;
    int local_map[VM_MAX_LOCALS];
    memcpy(saved_err_next, ErrNext, sizeof(jmp_buf));

    /* Pretend we're inside a running program rather than at the REPL.
     * Several interp commands (cmd_files, cmd_load, cmd_new, …) branch
     * on `CurrentLinePtr == NULL` and call ClearRuntime / ClearVars
     * which wipes the entire MMHeap. With shared bc_alloc + MMHeap
     * (matching device), that wipe also frees the live VMState mid-
     * dispatch and the next opcode segfaults. Setting a non-NULL
     * sentinel here puts those commands on their program-driven path. */
    if (!CurrentLinePtr) CurrentLinePtr = buf;
    int bridge_level = 0;

    bc_bridge_last_vm_line = (int)vm->current_line;
    bridge_note_stmt(tok, len);
    if (bc_debug_hooks && bc_debug_hooks->report_run) bc_debug_hooks->report_run((int)vm->current_line);

    {
        /* The VM's variables are declared from its side: mirror them into
         * the interpreter's table even under OPTION EXPLICIT. */
        int saved_explicit = OptionExplicit;
        OptionExplicit = false;
        bridge_before(vm);
        const uint16_t * list = NULL;
        int count = bridge_site_locals(vm, tok, 3, &list);
        bridge_level = sync_vm_locals_to_mmbasic(vm, local_map, list, count);
        OptionExplicit = saved_explicit;
    }

    int saved_exec_depth = ExecDepth;
    if (setjmp(ErrNext) == 0) {
        if (is_cmd) {
            int cmd_idx = bridge_decode_cmd(buf);
            if (cmd_idx < 0 || cmd_idx >= CommandTableSize) {
                bc_vm_error(vm, "Bridge: invalid command token %d", cmd_idx);
                return;
            }
            cmdtoken = cmd_idx;
            cmdline = buf + 2;
            nextstmt = buf + len;
            if (commandtbl[cmd_idx].fptr == cmd_trace) bc_vm_trace_publish(); // TRACE LIST reads it
            commandtbl[cmd_idx].fptr();
        } else {
            /* User-defined SUB call — e.g. `MovePoint p, 5, 10` where MovePoint
             * takes a struct param (Phase 7) so the VM compiler bridged it.
             *
             * DefinedSubFun for SUBs is non-transitional: it pushes the caller's
             * `nextstmt` onto gosubstack and sets nextstmt to the sub body, then
             * returns.  The interpreter's main ExecuteProgram loop would normally
             * drive the body; in the bridge we do that ourselves.  A double-NUL
             * sentinel makes ExecuteProgram exit when `End Sub` / `Exit Sub`
             * pops us back. */
            /* the interpreter's errors for a statement that is neither */
            if (!isnamestart((unsigned char)buf[0])) {
                if (buf[0] == '~') error("Unknown command");
                error("Invalid character: @", (int)buf[0]);
            }
            int idx = FindSubFun(buf, 0);
            if (idx < 0) error("Unknown command");
            static unsigned char sub_ret_sentinel[4] = {0, 0, 0, 0};
            unsigned char * pre_nextstmt = nextstmt;
            cmdline = buf;
            nextstmt = sub_ret_sentinel;
            DefinedSubFun(false, buf, idx, NULL, NULL, NULL, NULL);
            if (nextstmt != sub_ret_sentinel) {
                /* DefinedSubFun set nextstmt to the sub body — drive the body via
                 * a scoped ExecuteProgram.  cmd_return (invoked by End Sub) will
                 * pop gosubstack back to sub_ret_sentinel, the loop exits. */
                ExecuteProgram(nextstmt);
            }
            nextstmt = pre_nextstmt;
        }
    } else {
        g_LocalIndex = saved_local_index;
        ExecDepth = saved_exec_depth; // the error may have come from a SUB body's ExecuteProgram
        ClearTempMemory();
    }
    memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));

    /* Sync modified variables back to VM.
     *
     * Order matters: drop the bridge-synthesised local frame BEFORE
     * bridge_after.  The array-rebinding pass in bridge_adopt
     * calls findvar() to re-resolve global arrays by name (`snd%()`), and
     * findvar's local-search runs first at g_LocalIndex.  If a bridged SUB
     * declares a scalar parameter whose name collides with a global array
     * (e.g. `Sub expl ex, ey, snd` versus a global `Dim snd%(4)`),
     * the local scalar shadows the global array and findvar returns the
     * scalar — raising "Array dimensions" against vindex pointing at the
     * scalar local rather than the array we meant to rebind.  Reading
     * local values must happen first while the level-1 entries exist;
     * the rebind has to run after they're gone. */
    sync_mmbasic_locals_to_vm(vm, local_map);
    if (bridge_level) ClearVars(bridge_level, 1);
    g_LocalIndex = saved_local_index;
    {
        int saved_explicit = OptionExplicit;
        OptionExplicit = false;
        bridge_after(vm);
        OptionExplicit = saved_explicit;
    }

    /* Successful return — clear the diagnostic so a subsequent error
     * (outside any bridge) isn't tagged with this VM line. */
    bc_bridge_last_vm_line = 0;

    /* Restore interpreter context */
    cmdtoken = saved_cmdtoken;
    cmdline = saved_cmdline;
    nextstmt = saved_nextstmt;
    CurrentLinePtr = saved_current_line;

    ClearTempMemory();
}

/*
 * bc_bridge_call_fun — Execute a bridged function.
 *
 * fun_idx is the tokentbl index of the function, or BC_BRIDGE_EVAL for an
 * expression (args) the interpreter evaluates.
 * args points to pre-tokenized argument bytes (what would go in ep).
 * arg_len is the length of the argument bytes (0 for T_FNA no-arg functions).
 * ret_type is the expected return type (T_INT, T_NBR, or T_STR).
 *
 * Sets up the interpreter's function-call globals (ep, targ) and calls
 * the function handler, then pushes the result onto the VM stack.
 */
static void bridge_call_fun(BCVMState * vm, uint16_t fun_idx, const uint8_t * args, uint16_t arg_len,
                            uint8_t ret_type, int report);

void bc_bridge_call_fun(BCVMState * vm, uint16_t fun_idx, const uint8_t * args, uint16_t arg_len, uint8_t ret_type) {
    bridge_call_fun(vm, fun_idx, args, arg_len, ret_type, 1);
}

/* report: a bridge the program runs, for the coverage report (not
 * bc_bridge_shadow's check) */
static void bridge_call_fun(BCVMState * vm, uint16_t fun_idx, const uint8_t * args, uint16_t arg_len,
                            uint8_t ret_type, int report) {
    if (fun_idx != BC_BRIDGE_EVAL && fun_idx >= (unsigned)TokenTableSize - 1) {
        bc_vm_error(vm, "Bridge: invalid function index %d", fun_idx);
        return;
    }

    /* Save interpreter context */
    int saved_targ = targ;
    unsigned char * saved_ep = ep;
    MMFLOAT saved_fret = fret;
    int64_t saved_iret = iret;
    unsigned char * saved_sret = sret;
    unsigned char * saved_cmdline = cmdline;
    int saved_local_index = g_LocalIndex;
    int local_map[VM_MAX_LOCALS];
    int bridge_level = 0;

    bc_bridge_last_vm_line = (int)vm->current_line;
    bridge_note_stmt(NULL, 0);
    if (report && bc_debug_hooks && bc_debug_hooks->report_run) bc_debug_hooks->report_run((int)vm->current_line);

    /* Sync VM variables to MMBasic table */
    {
        /* The VM's variables are declared from its side: mirror them into
         * the interpreter's table even under OPTION EXPLICIT. */
        int saved_explicit = OptionExplicit;
        OptionExplicit = false;
        bridge_before(vm);
        const uint16_t * list = NULL;
        int count = bridge_site_locals(vm, args, 5, &list);
        bridge_level = sync_vm_locals_to_mmbasic(vm, local_map, list, count);
        OptionExplicit = saved_explicit;
    }

    /* Set up function arguments in ep */
    if (arg_len > 0) {
        ep = GetTempMemory(STRINGSIZE);
        memcpy(ep, args, arg_len);
        ep[arg_len] = 0;
    } else {
        ep = GetTempMemory(1);
        ep[0] = 0;
    }
    /* In the interpreter a function runs inside a statement, with cmdline
     * on that statement's arguments; the file functions read it. */
    if (!cmdline) cmdline = ep;

    /* An error in the function under ON ERROR SKIP/IGNORE comes back here:
     * put the interpreter's and the VM's state back, then hand the error on
     * to the VM, which abandons the statement. */
    jmp_buf saved_err_next;
    memcpy(saved_err_next, ErrNext, sizeof(jmp_buf));
    int saved_exec_depth = ExecDepth;
    if (setjmp(ErrNext) != 0) {
        memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));
        ExecDepth = saved_exec_depth;
        sync_mmbasic_locals_to_vm(vm, local_map);
        if (bridge_level) ClearVars(bridge_level, 1);
        g_LocalIndex = saved_local_index;
        {
            int saved_explicit = OptionExplicit;
            OptionExplicit = false;
            bridge_after(vm);
            OptionExplicit = saved_explicit;
        }
        bc_bridge_last_vm_line = 0;
        targ = saved_targ;
        ep = saved_ep;
        fret = saved_fret;
        iret = saved_iret;
        sret = saved_sret;
        cmdline = saved_cmdline;
        longjmp(ErrNext, 1);
    }

    targ = ret_type;
    if (fun_idx == BC_BRIDGE_EVAL) {
        unsigned char * s;
        evaluate(ep, &fret, &iret, &s, &targ, false);
        sret = s;
    } else {
        tokentbl[fun_idx].fptr();
    }

    /* Capture result before cleanup.  Functions that choose their result
     * type at run time report it in targ; convert a number to the type the
     * compiled code expects, as the interpreter's assignment would. */
    MMFLOAT result_f = fret;
    int64_t result_i = iret;
    unsigned char * result_s = sret;
    if (targ != ret_type) {
        if (ret_type == T_STR && (targ & (T_NBR | T_INT))) error("Expected a string");
        if (ret_type != T_STR && (targ & T_STR)) error("Expected a number");
        if (ret_type == T_NBR && (targ & T_INT)) result_f = (MMFLOAT)iret;
        if (ret_type == T_INT && (targ & T_NBR)) result_i = FloatToInt64(fret);
    }
    memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));

    /* Sync modified variables back to VM.  See bc_bridge_call_cmd for why
     * the local frame must be dropped before bridge_after. */
    sync_mmbasic_locals_to_vm(vm, local_map);
    if (bridge_level) ClearVars(bridge_level, 1);
    g_LocalIndex = saved_local_index;
    {
        int saved_explicit = OptionExplicit;
        OptionExplicit = false;
        bridge_after(vm);
        OptionExplicit = saved_explicit;
    }
    bc_bridge_last_vm_line = 0;

    /* Push result onto VM stack */
    if (ret_type == T_INT) {
        if (vm->sp + 1 >= VM_STACK_SIZE) {
            bc_vm_error(vm, "Stack overflow");
            goto cleanup;
        }
        vm->sp++;
        vm->stack[vm->sp].i = result_i;
        vm->stack_types[vm->sp] = T_INT;
    } else if (ret_type == T_NBR) {
        if (vm->sp + 1 >= VM_STACK_SIZE) {
            bc_vm_error(vm, "Stack overflow");
            goto cleanup;
        }
        vm->sp++;
        vm->stack[vm->sp].f = result_f;
        vm->stack_types[vm->sp] = T_NBR;
    } else if (ret_type == T_STR) {
        /* Copy string to VM temp storage before ClearTempMemory */
        uint8_t * temp = &vm->str_temp[vm->str_temp_idx & 3][0];
        vm->str_temp_idx = (vm->str_temp_idx + 1) & 3;
        if (result_s) {
            int slen = *result_s;
            memcpy(temp, result_s, slen + 1);
        } else {
            temp[0] = 0;
        }
        if (vm->sp + 1 >= VM_STACK_SIZE) {
            bc_vm_error(vm, "Stack overflow");
            goto cleanup;
        }
        vm->sp++;
        vm->stack[vm->sp].s = temp;
        vm->stack_types[vm->sp] = T_STR;
    }

cleanup:
    /* Restore interpreter context */
    targ = saved_targ;
    ep = saved_ep;
    cmdline = saved_cmdline;
    fret = saved_fret;
    iret = saved_iret;
    sret = saved_sret;

    ClearTempMemory();
}

/* ------------------------------------------------------------------ */
/*  Bridge subfun[] population                                         */
/* ------------------------------------------------------------------ */

/*
 * When the VM bridges back to the interpreter (bc_bridge_call_cmd /
 * bc_bridge_call_fun) and the bridged statement's expression references
 * a user-defined SUB or FUNCTION, the interpreter's expression evaluator
 * calls FindSubFun() — which looks in the name index made from subfun[].
 *
 * bc_run_source_string_ex compiles the program directly to VM bytecode
 * without routing through PrepareProgram, so subfun[] stays empty and
 * the bridged name lookup fails — user-function calls inside bridged
 * args surface as "Dimensions" or "Unknown command" errors.
 *
 * bc_bridge_prepare_subfun solves this by tokenising the raw source
 * into a RAM side-buffer and then scanning that buffer for SUB / FUN /
 * CSUB tokens, wiring subfun[] entries to point into our buffer. No
 * flash writes on device; on host we bypass ProgMemory entirely so we
 * don't disturb whatever the interpreter-oracle comparison loaded.
 *
 * bc_bridge_release_subfun_buffer frees the buffer and nulls subfun[].
 */

static unsigned char * g_bridge_prog_buf = NULL;

unsigned char * bc_bridge_get_prog_buf(void) {
    return g_bridge_prog_buf;
}

void bc_bridge_release_subfun_buffer(void) {
    if (g_bridge_prog_buf) {
        BC_FREE(g_bridge_prog_buf);
        g_bridge_prog_buf = NULL;
    }
    for (int i = 0; i < MAXSUBFUN; i++) subfun[i] = NULL;
    NameIndexFree();
}

/* Points subfun[] at the SUBs and FUNCTIONs in the tokenised program buf. */
static void bridge_scan_subfun(unsigned char * buf) {
    /* Scan tokenised buffer for SUB/FUN/CSUB tokens and populate
     * subfun[]. Mirrors PrepareProgramExt's core walk without its
     * ErrAbort / CFunction-scanning paths. */
    for (int i = 0; i < MAXSUBFUN; i++) subfun[i] = NULL;
    int si = 0;
    unsigned char * p = buf;
    while (*p != 0xff && si < MAXSUBFUN) {
        /* Skip leading whitespace / label prefix. The interpreter walks
         * this via GetNextCommand; for a pristine tokeniser output stream
         * skipspace is enough. */
        while (*p == ' ' || *p == T_NEWLINE || *p == T_LINENBR) {
            if (*p == T_LINENBR) {
                p += 3;
                continue;
            }
            p++;
        }
        if (*p == 0) {
            p++;
            if (*p == 0) break; /* double-zero = end-of-program */
            continue;
        }
        /* Inline commandtbl_decode — it's static inline in MMBasic.c and
         * not exported through MMBasic.h. */
        CommandToken tkn = (CommandToken)((p[0] & 0x7f) | ((p[1] & 0x7f) << 7));
        if (tkn == cmdSUB || tkn == cmdFUN || tkn == cmdCSUB) {
            subfun[si++] = p;
        }
        while (*p) p++; /* skip to end-of-element */
    }

    /* The name index for the SUBs, FUNCTIONs and labels in buf */
    NameIndexBuildFor(buf);
}

int bc_bridge_prepare_subfun(const char * source) {
    if (!source || !*source) {
        bc_bridge_release_subfun_buffer();
        return 0;
    }

    /* Tokenised form is typically <= source length. Add headroom for
     * per-line terminators + 0xff end-of-program sentinel.
     *
     * Allocate FIRST, then release the old buffer + clobber subfun[].
     * Releasing first would wipe the prior PrepareProgram state on device
     * — and if the BC_ALLOC then fails (rp2040 with combined bc_alloc /
     * MMHeap pressure) the bridged-call lookup would see an empty
     * subfun[] instead of the still-correct prior table. Symptom on
     * device was "Bridge: unknown SUB <name>" after RUN-then-FRUN.
     *
     * Filtering to SUB/FUNCTION/CSUB-only blocks would cut this in half
     * but breaks findlabel (bc_runtime.c points ProgMemory at this
     * buffer during bridged execution, and label refs like TILEMAP
     * CREATE <label> / RESTORE <label> / GOTO <label> need the full
     * program). Keep the whole program tokenised. */
    size_t src_len = strlen(source);
    size_t cap = src_len + 64;
    /* An empty line tokenises to two bytes against its one-byte newline. */
    for (const char * q = source; *q; q++)
        if (*q == '\n' && (q == source || q[-1] == '\n')) cap++;
    unsigned char * buf = (unsigned char *)BC_ALLOC(cap);
    if (!buf) return -1;
    bc_bridge_release_subfun_buffer();
    /* 0xff fill so the tail acts as the end-of-program sentinel that
     * the standard MMBasic walker (and our scan below) look for. */
    memset(buf, 0xff, cap);

    /* Save caller's line-buffer state — tokenise() writes tknbuf/inpbuf. */
    unsigned char saved_inpbuf[STRINGSIZE];
    unsigned char saved_tknbuf[STRINGSIZE];
    memcpy(saved_inpbuf, inpbuf, STRINGSIZE);
    memcpy(saved_tknbuf, tknbuf, STRINGSIZE);

    unsigned char * pm = buf;
    const char * line = source;
    while (*line) {
        const char * eol = strchr(line, '\n');
        size_t len = eol ? (size_t)(eol - line) : strlen(line);
        if (len > 0 && line[len - 1] == '\r') len--;
        if (len >= STRINGSIZE) len = STRINGSIZE - 1;

        if (len > 0) {
            memcpy(inpbuf, line, len);
            inpbuf[len] = '\0';
            tokenise(0);

            /* tokenise() terminates tknbuf with two zero bytes. T_LINENBR
             * embeds single zero bytes, so walk until two consecutive
             * zeros (same pattern used by SaveProgramToFlash). */
            unsigned char * tp = tknbuf;
            while (!(tp[0] == 0 && tp[1] == 0)) {
                if ((size_t)(pm - buf) >= cap - 3) goto buf_full;
                *pm++ = *tp++;
            }
            *pm++ = 0; /* element terminator */
        } else {
            /* An empty line stays a line, as in ProgMemory, so the n-th
             * T_NEWLINE is source line n. */
            if ((size_t)(pm - buf) >= cap - 4) goto buf_full;
            *pm++ = T_NEWLINE;
            *pm++ = 0;
        }
        line = eol ? eol + 1 : line + strlen(line);
    }
buf_full:
    *pm++ = 0; /* program terminator byte 1 */
    *pm++ = 0; /* program terminator byte 2 */

    memcpy(inpbuf, saved_inpbuf, STRINGSIZE);
    memcpy(tknbuf, saved_tknbuf, STRINGSIZE);

    bridge_scan_subfun(buf);

    g_bridge_prog_buf = buf;
    return 0;
}

/* While a FRUN of a file is stopped the prompt has no SUB table, as after
 * it ends; CONTINUE puts it back. */
void bc_bridge_hide_subfun(void) {
    for (int i = 0; i < MAXSUBFUN; i++) subfun[i] = NULL;
    NameIndexFree();
}

void bc_bridge_show_subfun(void) {
    if (g_bridge_prog_buf) bridge_scan_subfun(g_bridge_prog_buf);
}

/* The heap was cleared, and the buffer with it. */
void bc_bridge_forget_subfun_buffer(void) {
    g_bridge_prog_buf = NULL;
}

/* ------------------------------------------------------------------ */
/*  The locals a bridged statement names                              */
/* ------------------------------------------------------------------ */

extern void cmd_execute(void);
extern void fun_eval(void);

/* The locals of SUB or FUNCTION sf that the bridged statement at offset
 * names, into out (at most max): their count, or -1 when it can reach any
 * of them, through EXECUTE or EVAL. A name inside a string counts, so
 * nothing the statement may reach is missed. */
int bc_bridge_site_scan(const BCCompiler * cs, uint16_t offset, int sf, uint16_t * out, int max) {
    const uint8_t * op = cs->code + offset;
    const uint8_t * p;
    uint16_t len;
    if (*op == OP_BRIDGE_CMD) {
        memcpy(&len, op + 1, 2);
        p = op + 3;
    } else if (*op == OP_SHADOW) {
        memcpy(&len, op + 3, 2);
        p = op + 5;
    } else {
        uint16_t fi;
        memcpy(&fi, op + 1, 2);
        memcpy(&len, op + 3, 2);
        p = op + 5;
        if (fi < TokenTableSize && tokentbl[fi].fptr == fun_eval) return -1;
    }
    int exec = -1;
    for (int c = 0; c < CommandTableSize; c++)
        if (commandtbl[c].fptr == cmd_execute) exec = c;
    const uint8_t exec0 = (uint8_t)((exec & 0x7f) | 0x80), exec1 = (uint8_t)(((exec >> 7) & 0x7f) | 0x80);

    const BCSubFun * f = &cs->subfuns[sf];
    const BCLocalMeta * meta = &cs->local_meta[cs->subfun_locals_base[sf]];
    const uint8_t * end = p + len;
    int n = 0;
    for (const uint8_t * q = p; q < end;) {
        if (*q >= C_BASETOKEN) {
            if (tokenfunction(*q) == fun_eval) return -1;
            if (exec >= 0 && q + 1 < end && q[0] == exec0 && q[1] == exec1) return -1;
            q++;
            continue;
        }
        if (!isnamestart(*q) || (q > p && isnamechar(q[-1]))) {
            q++;
            continue;
        }
        const uint8_t * w = q;
        while (q < end && isnamechar(*q)) q++;
        // A dot can be part of a local name or a struct member selector.
        // Prefer the complete name. If ambiguous, expose the whole frame.
        int wl = (int)(q - w);
        int matched = 0;
        for (int i = 0; i < f->nlocals; i++) {
            if (slot_name_len_for_vartbl(meta[i].name) != wl || strncasecmp(meta[i].name, (const char *)w, wl) != 0)
                continue;
            matched = 1;
            int seen = 0;
            for (int k = 0; k < n && !seen; k++) seen = out[k] == i;
            if (seen) continue;
            if (n >= max) return -1;
            out[n++] = (uint16_t)i;
        }
        if (!matched && memchr(w, '.', wl)) return -1;
    }
    return n;
}

/* The text of a value under OPTION COMPILE SHADOW, for its message. */
static void bridge_shadow_text(char * out, size_t len, uint8_t type, const BCValue * v) {
    if (type == T_STR) {
        int n = v->s ? v->s[0] : 0;
        if (n > (int)len - 3) n = (int)len - 3;
        out[0] = '"';
        if (n > 0) memcpy(out + 1, v->s + 1, (size_t)n);
        out[n + 1] = '"';
        out[n + 2] = 0;
    } else if (type == T_NBR) {
        FloatToStr(out, v->f, 0, STR_AUTO_PRECISION, ' ');
    } else {
        IntToStr(out, v->i, 10);
    }
}

/*
 * bc_bridge_shadow — OPTION COMPILE SHADOW's check of the value on top of
 * the VM's stack: the interpreter evaluates text, the expression it was
 * compiled from, and the program stops with an error at the first bit that
 * differs. kind is the value's type, with BC_SHADOW_COND for a condition,
 * where only its truth is compared. The stack is left as it was.
 */
void __attribute__((noinline)) bc_bridge_shadow(BCVMState * vm, uint16_t kind, const uint8_t * text, uint16_t len) {
    const uint8_t type = (uint8_t)(kind & 0xFF);
    const int cond = (kind & BC_SHADOW_COND) != 0;
    BCValue compiled = vm->stack[vm->sp];
    uint8_t str[STRINGSIZE]; /* the compiled string: the evaluation may reuse its buffer */
    if (type == T_STR) {
        int n = compiled.s ? compiled.s[0] : 0;
        str[0] = (uint8_t)n;
        if (n) memcpy(str + 1, compiled.s + 1, (size_t)n);
        compiled.s = str;
    }
    if (bc_debug_hooks && bc_debug_hooks->shadow_skew) bc_debug_hooks->shadow_skew(kind, &compiled);

    bridge_call_fun(vm, BC_BRIDGE_EVAL, text, len, cond ? T_NBR : type, 0);
    BCValue interp = vm->stack[vm->sp];
    vm->sp--;

    char a[48], b[48];
    if (cond) {
        int c = type == T_NBR ? compiled.f != 0 : compiled.i != 0;
        int t = interp.f != 0;
        if (c == t) return;
        bc_vm_error(vm, "SHADOW: condition compiled %d, text %d", c, t);
        return;
    }
    if (type == T_STR) {
        if (interp.s[0] == compiled.s[0] && memcmp(interp.s + 1, compiled.s + 1, compiled.s[0]) == 0) return;
    } else if (memcmp(&interp, &compiled, sizeof(BCValue)) == 0) {
        return;
    }
    bridge_shadow_text(a, sizeof(a), type, &compiled);
    bridge_shadow_text(b, sizeof(b), type, &interp);
    bc_vm_error(vm, "SHADOW: compiled %s, text %s", a, b);
}
