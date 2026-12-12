#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc_alloc.h"
#include "bc_compiler_internal.h"
#include "bc_source.h"
#include "MMBasic.h"
#include "Memory.h"
#include "Draw.h"
#include "vm_sys_pin.h"
#include "vm_sys_file.h"

/* Maximum lines in an '!ASM block.  Heap-allocated on demand, so this is
 * the cap on buffer size rather than a per-compile cost.  128 is plenty —
 * real '!ASM blocks in this repo are <50 lines. */
#define ASM_MAX_LINES 128
#define ASM_MAX_LINE_LEN 128

typedef struct {
    int line_no;
    int fast_next_loop; /* set by '!FAST directive, consumed by next loop */

    /* '!ASM block accumulation state.  The line buffers are ~33 KB, which is
     * far larger than the RP2040 core0 stack (2 KB), so they are heap-allocated
     * on first use inside an '!ASM block and freed at '!ENDASM.  Keeping the
     * frontend struct small keeps bc_compile_source stack-safe on rp2040. */
    int asm_active; /* 1 while inside '!ASM...'!ENDASM */
    int asm_line_count;
    int asm_start_line;                  /* source line of '!ASM directive */
    char (*asm_lines)[ASM_MAX_LINE_LEN]; /* [ASM_MAX_LINES] — alloc on demand */
    int * asm_line_nos;                  /* [ASM_MAX_LINES] — alloc on demand */

    /* TYPE…END TYPE state.  In --vm mode PrepareProgramExt doesn't run (the
     * source is compiled straight into bytecode), so the compiler has to
     * populate g_structtbl itself.  We accumulate members into
     * `struct_def_inprogress` as they arrive; on END TYPE we paste the result
     * into g_structtbl[g_structcnt++].  In --interp + compare modes the
     * entries may already exist from PrepareProgramExt — InitBasic resets
     * g_structtbl, and compile-time duplicates are an upstream error. */
    int in_type_block;
    struct s_structdef * struct_def_inprogress; /* NULL outside TYPE blocks */

    /* FUNCTION foo(...) AS <struct>  (Phase 6) OR
     * SUB/FUNCTION foo(... As <struct>, ...)  (Phase 7)
     * Both cases bridge every call to the interpreter so the VM never
     * executes the body.  The flag is set when we see the opening header
     * and cleared on the matching END SUB / END FUNCTION. */
    int in_struct_fn;

    /* Phase 13: set during prescan if the program uses STRUCT EXTRACT or
     * STRUCT INSERT.  Those commands memcpy into/from a flat array
     * assuming the interpreter's contiguous `(len+1) * N` string layout,
     * but the VM stores `DIM s$(n)` as an array of `BCValue` (pointer +
     * padding) pointing to per-element 256-byte buffers.  When bridged
     * and aliased through `v->val.s = arr->data`, the interpreter walks
     * the pointer array as if it were contiguous strings and corrupts
     * memory.  When this flag is set, DIMs that allocate non-struct
     * string arrays also bridge, so the array lives in the interpreter's variables with
     * the contiguous layout the bridged EXTRACT/INSERT expects. */
    int uses_struct_extract_insert;

    /* Set by `OPTION ESCAPE`: backslash escape sequences in string constants
     * are decoded at compile time (matches the interpreter's tokeniser). */
    int escape_active;
} BCSourceFrontend;

static int source_asm_buf_alloc(BCSourceFrontend * fe) {
    if (fe->asm_lines && fe->asm_line_nos) return 0;
    fe->asm_lines = (char (*)[ASM_MAX_LINE_LEN])BC_ALLOC(sizeof(char) * ASM_MAX_LINES * ASM_MAX_LINE_LEN);
    fe->asm_line_nos = (int *)BC_ALLOC(sizeof(int) * ASM_MAX_LINES);
    if (!fe->asm_lines || !fe->asm_line_nos) {
        if (fe->asm_lines) {
            BC_FREE(fe->asm_lines);
            fe->asm_lines = NULL;
        }
        if (fe->asm_line_nos) {
            BC_FREE(fe->asm_line_nos);
            fe->asm_line_nos = NULL;
        }
        return -1;
    }
    return 0;
}

static void source_asm_buf_free(BCSourceFrontend * fe) {
    if (fe->asm_lines) {
        BC_FREE(fe->asm_lines);
        fe->asm_lines = NULL;
    }
    if (fe->asm_line_nos) {
        BC_FREE(fe->asm_line_nos);
        fe->asm_line_nos = NULL;
    }
}

int bc_opt_level = 1;

static uint8_t source_parse_expression(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp);
static uint8_t source_parse_expression_n(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp);
static void source_compile_statement(BCSourceFrontend * fe, BCCompiler * cs, const char * stmt);
static void source_link_stmt(BCCompiler * cs);
static void source_emit_line_marker(BCCompiler * cs, int line_no);
static const char * source_find_keyword_outside_string(const char * p, const char * kw);
static int source_compile_call_args(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                    int require_parens, int sf_idx);
static int source_parse_array_indices(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp);
static void source_emit_bridge_for_stmt(BCCompiler * cs, const char * stmt);
static void source_bridge_because_fun(int tok_idx);
static uint8_t source_parse_condition(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp);
/* Where the text of a value starts, and what the compiler had counted
 * there: see source_shadow_wanted. */
typedef struct {
    const char * text;
    uint32_t code;
    uint16_t bridges, impure;
} SourceShadowMark;
static inline void source_shadow_mark(const BCCompiler * cs, const char * text, SourceShadowMark * m) {
    m->text = text;
    m->code = cs->code_len;
    m->bridges = cs->bridges;
    m->impure = cs->shadow_impure;
}
static int source_shadow_wanted(const BCSourceFrontend * fe, const BCCompiler * cs, const SourceShadowMark * m);
static void source_shadow_check(const BCSourceFrontend * fe, BCCompiler * cs, const SourceShadowMark * m,
                                const char * end, uint16_t kind);
static uint8_t source_shadow_value(const BCSourceFrontend * fe, BCCompiler * cs, const SourceShadowMark * m,
                                   const char * end, uint8_t etype, uint8_t want);
static uint8_t source_parse_expression_bridged(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                               const char * end, uint8_t want);
static void source_emit_int_conversion(BCCompiler * cs, uint8_t type);
/* Expression type inside the expression parser only: a number that is an
 * integer or a float depending on the values at run time (integer ^
 * integer).  source_parse_expression turns it into a float; PRINT, STR$
 * and assignment take it as it is. */
#define BC_T_NUM 0x80
static void source_emit_syscall(BCCompiler * cs, uint16_t sysid, uint8_t argc,
                                const uint8_t * aux, uint8_t auxlen);
static void source_emit_syscall_noaux(BCCompiler * cs, uint16_t sysid, uint8_t argc);
static int source_ctrlval_numeric_hint = 0;
/* Right-hand side of the assignment being compiled and the type of its
 * target.  A bridged function whose result type is only known at run time
 * (EVAL, CALL) takes the target's type when it is the whole right-hand side. */
static const char * source_rhs_start = NULL;
/* The compiler bc_compile_source is running, for the name parser's errors. */
static BCCompiler * source_active_cs = NULL;
static uint8_t source_rhs_type = 0;
/* Why the statement being compiled holds a bridge, for the coverage report
 * (MM.INFO(COMPILE), --vm-report): its first bridge's reason. */
static char source_bridge_why[40];

static void source_skip_space(const char ** pp) {
    while (**pp == ' ' || **pp == '\t') (*pp)++;
}

static int source_keyword(const char ** pp, const char * kw) {
    const char * p = *pp;
    unsigned char next;
    size_t len = strlen(kw);
    if (strncasecmp(p, kw, len) != 0) return 0;
    next = (unsigned char)p[len];
    if (isnamechar(next) || next == '$' || next == '%' || next == '!') return 0;
    *pp = p + len;
    return 1;
}

/* OPTION DEFAULT's type: T_INT, T_NBR, T_STR or T_NOTYPE (NONE), -1 for none of them */
static int source_option_default_word(const char * p) {
    source_skip_space(&p);
    if (source_keyword(&p, "INTEGER")) return T_INT;
    if (source_keyword(&p, "FLOAT")) return T_NBR;
    if (source_keyword(&p, "STRING")) return T_STR;
    if (source_keyword(&p, "NONE")) return T_NOTYPE;
    return -1;
}

static int source_line_empty_or_comment(const char * p) {
    source_skip_space(&p);
    return *p == '\0' || *p == '\'' ||
           (strncasecmp(p, "REM", 3) == 0 && !isnamechar((unsigned char)p[3]));
}

static void source_statement_end(BCCompiler * cs, const char * p) {
    source_skip_space(&p);
    if (*p != '\0' && *p != '\'')
        bc_set_error(cs, "Unexpected text: %.24s", p); /* the interpreter's checkend() */
}

static void source_insert_byte(BCCompiler * cs, uint32_t pos, uint8_t b) {
    if (cs->code_len >= BC_MAX_CODE) {
        bc_set_limit_error(cs, "Bytecode overflow (%d bytes)", BC_MAX_CODE);
        return;
    }
    if (pos > cs->code_len) {
        bc_set_limit_error(cs, "Internal source compiler error");
        return;
    }
    memmove(&cs->code[pos + 1], &cs->code[pos], cs->code_len - pos);
    cs->code[pos] = b;
    cs->code_len++;
    if (cs->cmp_end != UINT32_MAX && pos < cs->cmp_end) cs->cmp_end++;
}

static void source_delete_bytes(BCCompiler * cs, uint32_t pos, uint32_t count) {
    if (count == 0) return;
    if (pos + count > cs->code_len) {
        bc_set_limit_error(cs, "Internal source compiler error");
        return;
    }
    memmove(&cs->code[pos], &cs->code[pos + count], cs->code_len - (pos + count));
    cs->code_len -= count;
    if (cs->cmp_end != UINT32_MAX && pos < cs->cmp_end)
        cs->cmp_end = pos + count <= cs->cmp_end ? cs->cmp_end - count : UINT32_MAX;
}

/* Drops the code from len on. */
static void source_truncate_code(BCCompiler * cs, uint32_t len) {
    cs->code_len = len;
    if (cs->cmp_end != UINT32_MAX && cs->cmp_end > len) cs->cmp_end = UINT32_MAX;
}

static int source_power_of_two_bits_i64(int64_t v) {
    int bits = 0;
    if (v <= 0) return -1;
    while ((v & 1) == 0) {
        v >>= 1;
        bits++;
    }
    return (v == 1) ? bits : -1;
}

static int source_try_fuse_mulshr(BCCompiler * cs, uint8_t left, uint8_t right,
                                  uint32_t expr_start, uint32_t right_start) {
    uint32_t mul_pos;
    uint32_t mul_len;
    int64_t divisor;
    int bits;

    if (bc_opt_level < 1) return 0;
    if (left != T_INT || right != T_INT) return 0;
    if (right_start < 1 || right_start + 9 != cs->code_len) return 0;
    if (cs->code[right_start - 1] != OP_MUL_I) return 0;
    if (cs->code[right_start] != OP_PUSH_INT) return 0;

    memcpy(&divisor, &cs->code[right_start + 1], sizeof(divisor));
    bits = source_power_of_two_bits_i64(divisor);
    if (bits < 0) return 0;

    mul_pos = right_start - 1;
    mul_len = mul_pos - expr_start;
    source_delete_bytes(cs, mul_pos, 1);
    if (cs->has_error) return 0;

    divisor = (int64_t)bits;
    cs->code[mul_pos] = OP_PUSH_INT;
    memcpy(&cs->code[mul_pos + 1], &divisor, sizeof(divisor));
    if (mul_len == 6 &&
        cs->code[expr_start] == OP_LOAD_I &&
        cs->code[expr_start + 3] == OP_LOAD_I &&
        memcmp(&cs->code[expr_start + 1], &cs->code[expr_start + 4], 2) == 0) {
        source_delete_bytes(cs, expr_start + 3, 3);
        if (cs->has_error) return 0;
        bc_emit_byte(cs, OP_MATH_SQRDIV);
        return 1;
    }
    if (mul_len == 6 &&
        cs->code[expr_start] == OP_LOAD_LOCAL_I &&
        cs->code[expr_start + 3] == OP_LOAD_LOCAL_I &&
        memcmp(&cs->code[expr_start + 1], &cs->code[expr_start + 4], 2) == 0) {
        source_delete_bytes(cs, expr_start + 3, 3);
        if (cs->has_error) return 0;
        bc_emit_byte(cs, OP_MATH_SQRDIV);
        return 1;
    }
    bc_emit_byte(cs, OP_MATH_MULDIV);
    return 1;
}

static int source_is_same_simple_int_load(BCCompiler * cs,
                                          uint32_t start_a, uint32_t end_a,
                                          uint32_t start_b, uint32_t end_b) {
    uint32_t len_a = end_a - start_a;
    uint32_t len_b = end_b - start_b;

    if (len_a != len_b) return 0;
    if (len_a == 3 &&
        cs->code[start_a] == OP_LOAD_I &&
        cs->code[start_b] == OP_LOAD_I &&
        memcmp(&cs->code[start_a + 1], &cs->code[start_b + 1], 2) == 0)
        return 1;
    if (len_a == 3 &&
        cs->code[start_a] == OP_LOAD_LOCAL_I &&
        cs->code[start_b] == OP_LOAD_LOCAL_I &&
        memcmp(&cs->code[start_a + 1], &cs->code[start_b + 1], 2) == 0)
        return 1;
    return 0;
}

static int source_try_fuse_mulshradd(BCCompiler * cs, uint8_t left, uint8_t right,
                                     uint32_t right_start, char op) {
    if (bc_opt_level < 1) return 0;
    if (op != '+') return 0;
    if (left != T_INT || right != T_INT) return 0;
    if (right_start < 1) return 0;
    if (cs->code[right_start - 1] != OP_MATH_MULSHR)
        return 0;
    source_delete_bytes(cs, right_start - 1, 1);
    if (cs->has_error) return 0;
    bc_emit_byte(cs, OP_MATH_MULSHRADD);
    return 1;
}

static int source_try_fuse_mov_assignment(BCCompiler * cs, uint32_t expr_start,
                                          uint16_t dst_slot, int dst_is_local,
                                          uint8_t vtype, uint8_t etype) {
    uint32_t expr_len = cs->code_len - expr_start;
    uint16_t src_slot;
    uint8_t mov_kind;
    uint16_t src_raw;
    uint16_t dst_raw = dst_is_local ? (uint16_t)(dst_slot | 0x8000u) : dst_slot;
    int src_is_local;

    if (bc_opt_level < 1) return 0;
    if (expr_len != 3) return 0;
    (void)etype;

    if (vtype == T_INT) {
        mov_kind = BC_MOV_INT;
        if (cs->code[expr_start] == OP_LOAD_LOCAL_I)
            src_is_local = 1;
        else if (cs->code[expr_start] == OP_LOAD_I)
            src_is_local = 0;
        else
            return 0;
    } else if (vtype == T_NBR) {
        mov_kind = BC_MOV_FLT;
        if (cs->code[expr_start] == OP_LOAD_LOCAL_F)
            src_is_local = 1;
        else if (cs->code[expr_start] == OP_LOAD_F)
            src_is_local = 0;
        else
            return 0;
    } else if (vtype == T_STR) {
        mov_kind = BC_MOV_STR;
        if (cs->code[expr_start] == OP_LOAD_LOCAL_S)
            src_is_local = 1;
        else if (cs->code[expr_start] == OP_LOAD_S)
            src_is_local = 0;
        else
            return 0;
    } else {
        return 0;
    }

    memcpy(&src_slot, &cs->code[expr_start + 1], sizeof(src_slot));
    src_raw = src_is_local ? (uint16_t)(src_slot | 0x8000u) : src_slot;

    source_delete_bytes(cs, expr_start, expr_len);
    if (cs->has_error) return 0;
    bc_emit_byte(cs, OP_MOV_VAR);
    bc_emit_byte(cs, mov_kind);
    bc_emit_u16(cs, src_raw);
    bc_emit_u16(cs, dst_raw);
    return 1;
}

/* A numeric compare op. A jump emitted straight after it may fuse with it:
 * only then, since the last byte of anything else (an operand, a bridged
 * expression's text) may have a compare op's value. */
static void source_emit_cmp_op(BCCompiler * cs, uint8_t op) {
    bc_emit_byte(cs, op);
    cs->cmp_end = cs->code_len;
}

static uint8_t source_jcmp_relation(uint8_t compare_op, uint8_t branch_op, uint8_t * jcmp_op) {
    if (branch_op != OP_JZ && branch_op != OP_JNZ) return 0;
    switch (compare_op) {
    case OP_EQ_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_EQ : BC_JCMP_NE;
    case OP_NE_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_NE : BC_JCMP_EQ;
    case OP_LT_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_LT : BC_JCMP_GE;
    case OP_GT_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_GT : BC_JCMP_LE;
    case OP_LE_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_LE : BC_JCMP_GT;
    case OP_GE_I:
        *jcmp_op = OP_JCMP_I;
        return (branch_op == OP_JNZ) ? BC_JCMP_GE : BC_JCMP_LT;
    case OP_EQ_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_EQ : BC_JCMP_NE;
    case OP_NE_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_NE : BC_JCMP_EQ;
    case OP_LT_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_LT : BC_JCMP_GE;
    case OP_GT_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_GT : BC_JCMP_LE;
    case OP_LE_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_LE : BC_JCMP_GT;
    case OP_GE_F:
        *jcmp_op = OP_JCMP_F;
        return (branch_op == OP_JNZ) ? BC_JCMP_GE : BC_JCMP_LT;
    default:
        return 0;
    }
}

static uint32_t source_emit_jmp_placeholder(BCCompiler * cs, uint8_t opcode) {
    uint8_t rel;
    uint8_t jcmp_op;
    if (bc_opt_level >= 1 && cs->code_len > 0 && cs->code_len == cs->cmp_end &&
        (rel = source_jcmp_relation(cs->code[cs->code_len - 1], opcode, &jcmp_op)) != 0) {
        source_delete_bytes(cs, cs->code_len - 1, 1);
        cs->cmp_end = UINT32_MAX;
        if (cs->has_error) return 0;
        bc_emit_byte(cs, jcmp_op);
        bc_emit_byte(cs, rel);
        uint32_t patch = cs->code_len;
        bc_emit_i16(cs, 0);
        return patch;
    }
    bc_emit_byte(cs, opcode);
    uint32_t patch = cs->code_len;
    bc_emit_i16(cs, 0);
    return patch;
}

static void source_patch_jmp_here(BCCompiler * cs, uint32_t patch_addr) {
    bc_patch_i16(cs, patch_addr, (int16_t)(cs->code_len - (patch_addr + 2)));
}

static void source_emit_rel_jump(BCCompiler * cs, uint8_t opcode, uint32_t target_addr) {
    uint8_t rel;
    uint8_t jcmp_op;
    if (bc_opt_level >= 1 && cs->code_len > 0 && cs->code_len == cs->cmp_end &&
        (rel = source_jcmp_relation(cs->code[cs->code_len - 1], opcode, &jcmp_op)) != 0) {
        source_delete_bytes(cs, cs->code_len - 1, 1);
        cs->cmp_end = UINT32_MAX;
        if (cs->has_error) return;
        bc_emit_byte(cs, jcmp_op);
        bc_emit_byte(cs, rel);
        bc_emit_i16(cs, (int16_t)(target_addr - (cs->code_len + 2)));
        return;
    }
    bc_emit_byte(cs, opcode);
    bc_emit_i16(cs, (int16_t)(target_addr - (cs->code_len + 2)));
}

static int source_parse_line_number(const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (!isdigit((unsigned char)*p)) return -1;
    int num = 0;
    while (isdigit((unsigned char)*p)) {
        num = num * 10 + (*p - '0');
        p++;
    }
    *pp = p;
    return num;
}

static void source_emit_abs_jump(BCCompiler * cs, uint8_t opcode, int lineno) {
    bc_emit_byte(cs, opcode);
    uint32_t patch = cs->code_len;
    bc_emit_u32(cs, 0);
    uint32_t target = bc_linemap_lookup(cs, (uint16_t)lineno);
    if (target != 0xFFFFFFFF)
        bc_patch_u32(cs, patch, target);
    else
        bc_add_fixup_line(cs, patch, lineno, 4, 0);
}

static int source_get_or_create_subfun(BCCompiler * cs, const char * name,
                                       int name_len, uint8_t return_type) {
    int idx = bc_find_subfun(cs, name, name_len);
    if (idx >= 0) {
        cs->subfuns[idx].return_type = return_type;
        return idx;
    }
    if (cs->subfun_count >= BC_MAX_SUBFUNS) {
        bc_set_limit_error(cs, "Too many SUB/FUNCTION definitions");
        return -1;
    }
    idx = cs->subfun_count++;
    int copy_len = name_len > MAXVARLEN ? MAXVARLEN : name_len;
    memcpy(cs->subfuns[idx].name, name, copy_len);
    cs->subfuns[idx].name[copy_len] = '\0';
    cs->subfuns[idx].return_type = return_type;
    cs->subfuns[idx].suffix = 0;
    return idx;
}

static int source_parse_varname(const char ** pp, char * name, int * name_len, uint8_t * type) {
    const char * p = *pp;
    source_skip_space(&p);
    if (!isnamestart((unsigned char)*p)) return 0;

    int len = 0;
    while (isnamechar((unsigned char)p[len]) && len < MAXVARLEN) {
        name[len] = p[len];
        len++;
    }
    while (isnamechar((unsigned char)p[len])) len++;

    *type = 0;
    if (p[len] == '%' || p[len] == '!' || p[len] == '$') {
        *type = bc_type_from_suffix(p[len]);
        if (len < MAXVARLEN) name[len] = p[len];
        len++;
    }

    /* A name is at most 31 characters, as in the interpreter; only a dotted
     * one (a STATIC's SUBNAME.VAR or a structure member path) may be 32. */
    int base_len = *type ? len - 1 : len;
    if (source_active_cs && (base_len > MAXVARLEN ||
                             (base_len == MAXVARLEN && memchr(p, '.', MAXVARLEN) == NULL)))
        bc_set_error(source_active_cs, "Variable name too long");

    int copy_len = len > MAXVARLEN ? MAXVARLEN : len;
    name[copy_len] = '\0';
    *name_len = copy_len;
    *pp = p + len;
    return 1;
}

/* A label reference read up to BC_MAX_LABEL_NAME characters: more name
 * characters after it make it too long, as the interpreter says. */
static int source_label_too_long(BCCompiler * cs, const char * p) {
    if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '.')) return 0;
    bc_set_error(cs, "Label too long");
    return 1;
}

/* A SUB or FUNCTION name is at most 31 characters, as in the interpreter. */
static void source_check_subfun_name(BCCompiler * cs, const char * p) {
    int n = 0;
    while (isnamechar((unsigned char)p[n])) n++;
    if (n >= MAXVARLEN) bc_set_error(cs, "Function name too long");
}

// LHS classifier — walks a struct-reference prefix WITHOUT emitting bytecode.
// Returns 1 if the prefix parses as a whole-struct reference (scalar struct,
// array element of struct, or chain terminating at a T_STRUCT member).  Does
// not advance the caller's parse state.  Used by the assignment dispatcher
// to bridge struct-to-struct stores to the interpreter.
static int source_lhs_is_whole_struct(BCCompiler * cs, const char * stmt_line) {
    const char * p = stmt_line;
    source_skip_space(&p);
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t stype = 0;
    const char * probe = p;
    if (!source_parse_varname(&probe, name, &name_len, &stype)) return 0;

    const char * dot = memchr(name, '.', name_len);
    int baselen = dot ? (int)(dot - name) : name_len;
    if (baselen == 0) return 0;
    uint16_t slot = bc_find_slot_any_type(cs, name, baselen);
    if (slot == 0xFFFF) return 0;
    if (cs->slots[slot].type != T_STRUCT) return 0;

    int current_idx = cs->slots[slot].struct_idx;
    if (current_idx < 0 || current_idx >= g_structcnt ||
        g_structtbl[current_idx] == NULL) return 0;

    int terminal_m_type = T_STRUCT; // slot-level access is whole-struct
    const char * dtp = dot ? (dot + 1) : NULL;
    int dtp_rem = dot ? (name_len - baselen - 1) : 0;
    const char * q = probe; // parse tail position

    // Optional outer `(…)` subscript after slot name (when slot is array-of-struct).
    source_skip_space(&q);
    if (*q == '(' && dtp_rem == 0) {
        int depth = 0;
        do {
            if (*q == '(')
                depth++;
            else if (*q == ')')
                depth--;
            else if (*q == 0)
                return 0;
            q++;
        } while (depth > 0);
        // Terminal is still whole-struct (array element).
    }

    int depth = 0;
    while (1) {
        if (++depth > MAX_STRUCT_NEST_DEPTH) return 0;

        // Consume leading '.' if present.
        unsigned char mname[MAXVARLEN + 1];
        int mlen = 0;
        if (dtp_rem > 0) {
            if (*dtp == '.') {
                dtp++;
                dtp_rem--;
            }
            while (dtp_rem > 0 && mlen < MAXVARLEN) {
                char c = *dtp;
                if (c == '.' || c == '(') break;
                mname[mlen++] = (unsigned char)mytoupper(c);
                dtp++;
                dtp_rem--;
            }
            if (mlen > 0 && (mname[mlen - 1] == '$' || mname[mlen - 1] == '%' || mname[mlen - 1] == '!'))
                mlen--;
        } else {
            source_skip_space(&q);
            if (*q != '.') break; // no more segments
            q++;
            source_skip_space(&q);
            while (isnamechar((unsigned char)*q) && *q != '.' && mlen < MAXVARLEN) {
                mname[mlen++] = (unsigned char)mytoupper(*q++);
            }
            if (*q == '$' || *q == '%' || *q == '!') q++;
        }
        if (mlen == 0) break;
        mname[mlen] = 0;

        int m_type = 0, m_offset = 0, m_size = 0;
        short m_dims[MAXDIM];
        int midx = FindStructMember(current_idx, mname,
                                    &m_type, &m_offset, &m_size, m_dims);
        if (midx < 0) return 0;
        terminal_m_type = m_type;

        // Skip any trailing `(…)` (we don't evaluate; just brace-match).
        source_skip_space(&q);
        if (*q == '(' && m_dims[0] != 0) {
            int d = 0;
            do {
                if (*q == '(')
                    d++;
                else if (*q == ')')
                    d--;
                else if (*q == 0)
                    return 0;
                q++;
            } while (d > 0);
        }

        // More to resolve?
        if (dtp_rem > 0 && *dtp == '.') continue;
        source_skip_space(&q);
        if (*q == '.') continue;
        break;
    }

    source_skip_space(&q);
    if (*q != '=') return 0;
    return terminal_m_type == T_STRUCT;
}

// Struct-chain walker — compiles `a.b.c`, `a(i).b.c`, `a.b(j).c(k)`, and the
// fully-general `a(i).b(j).c(k).d` into the appropriate opcode:
//   * All-scalar chain            → OP_LOAD/STORE_STRUCT_FIELD_*
//   * Outer-index-only chain      → OP_LOAD/STORE_STRUCT_ELEM_*
//   * Any intermediate `(idx)`    → OP_LOAD/STORE_STRUCT_NESTED_*  (Phase 4)
//
// The walker emits each `(idx)` expression inline as it encounters the segment
// so runtime indices end up on the stack in the order the NESTED opcode expects
// (outermost outer index first, then innermost-nested-first for pops).

#define CHAIN_MAX_NESTED 8

typedef struct {
    int is_indexed; /* 1 if `(idx)` followed this member */
    int const_off;  /* offset added to base before indexing */
    int stride;     /* sizeof(elem) when indexed */
    int m_type;     /* T_INT/T_NBR/T_STR/T_STRUCT */
    int m_size;     /* member size (struct-idx for T_STRUCT, len for T_STR) */
} ChainSeg;

// Walk the `.member[(idx)]…` tail starting from `current_struct_idx`.
// Returns 0 on error (bc_set_error called), 1 on success.
// On return:
//   *leaf_type  = terminal member's storage type (T_INT/T_NBR/T_STR)
//   *leaf_size  = terminal member's .size field (string maxlen or struct idx)
//   *nested_nseg = count of indexed segments (emitted index exprs are on stack)
//   nested_off[i], nested_stride[i] = per-nested-segment const+stride (i < *nested_nseg)
//   *scalar_total_offset = offset to add to the base pointer for all-scalar chains
//      (only meaningful when *nested_nseg == 0, else caller uses nested segs + final_offset)
//   *final_offset = trailing scalar offset after the last indexed segment
//      (only meaningful when *nested_nseg > 0)
static int source_walk_struct_tail(BCSourceFrontend * fe, BCCompiler * cs,
                                   int current_struct_idx,
                                   const char * dotted_tail, int dotted_tail_len,
                                   const char ** pp,
                                   int * leaf_type, int * leaf_size,
                                   int * nested_nseg,
                                   int nested_off[CHAIN_MAX_NESTED],
                                   int nested_stride[CHAIN_MAX_NESTED],
                                   int * scalar_total_offset,
                                   int * final_offset) {
    const char * dtp = dotted_tail;
    int dtp_rem = dotted_tail_len;
    const char * p = *pp;
    int accum_off = 0; // accumulating const offset for the current (pre-index) run
    int nseg = 0;
    int depth = 0;
    int term_type = 0;
    int term_size = 0;

    while (1) {
        if (++depth > MAX_STRUCT_NEST_DEPTH) {
            bc_set_error(cs, "Structure nesting too deep");
            return 0;
        }

        // Pull the next member name.  Read first from dotted_tail (the member
        // path captured by the tokenizer — dots included) while characters
        // remain; fall through to the parse stream once it's exhausted.  We
        // always consume the leading '.' here so the "more to resolve" block
        // below can leave the '.' un-consumed and stay symmetric.
        unsigned char mname[MAXVARLEN + 1];
        int mlen = 0;
        if (dtp_rem > 0) {
            if (*dtp == '.') {
                dtp++;
                dtp_rem--;
            } // eat any leading dot
            while (dtp_rem > 0 && mlen < MAXVARLEN) {
                char c = *dtp;
                if (c == '.' || c == '(') break;
                mname[mlen++] = (unsigned char)mytoupper(c);
                dtp++;
                dtp_rem--;
            }
            if (mlen > 0 && (mname[mlen - 1] == '$' || mname[mlen - 1] == '%' || mname[mlen - 1] == '!')) {
                mlen--;
            }
        } else {
            source_skip_space(&p);
            if (*p == '.') p++;
            source_skip_space(&p);
            // `isnamechar` also matches `.`, so read one segment only.
            while (isnamechar((unsigned char)*p) && *p != '.' && mlen < MAXVARLEN) {
                mname[mlen++] = (unsigned char)mytoupper(*p++);
            }
            if (*p == '$' || *p == '%' || *p == '!') p++;
        }
        mname[mlen] = 0;
        if (mlen == 0) {
            bc_set_error(cs, "Empty struct member name");
            return 0;
        }

        int m_type = 0, m_offset = 0, m_size = 0;
        short m_dims[MAXDIM];
        int midx = FindStructMember(current_struct_idx, mname,
                                    &m_type, &m_offset, &m_size, m_dims);
        if (midx < 0) {
            bc_set_error(cs, "Unknown struct member: %s", (const char *)mname);
            return 0;
        }

        // Is this member indexed in the source?  Either "(idx)" in the parse
        // stream (most common), or we've exhausted the dotted_tail and the
        // tail now has `(`.
        int indexed = 0;
        {
            const char * q;
            if (dtp_rem > 0 && *dtp == '(') {
                // Shouldn't happen — tokenizer would have stopped before `(`.
                // Guard anyway.
                bc_set_error(cs, "Index in struct path prefix not supported");
                return 0;
            }
            q = p;
            source_skip_space(&q);
            if (*q == '(' && m_dims[0] != 0) indexed = 1;
        }

        if (indexed) {
            if (nseg >= CHAIN_MAX_NESTED) {
                bc_set_error(cs, "Too many nested struct indices (max %d)", CHAIN_MAX_NESTED);
                return 0;
            }
            // Parse and emit index expressions — expected one per dim.
            int expected_dims = 0;
            for (int di = 0; di < MAXDIM && m_dims[di] != 0; di++) expected_dims++;
            if (expected_dims != 1) {
                // Multi-dim nested-array members aren't supported in this phase
                // (acceptance tests 51-54 only use 1-D nested arrays).  Fall
                // through to error so we know if a program needs it.
                bc_set_error(cs, "Multi-dim nested struct member array not yet supported");
                return 0;
            }
            source_skip_space(&p);
            if (*p != '(') {
                bc_set_error(cs, "Expected '(' for struct member array index");
                return 0;
            }
            p++;
            uint8_t ix_type = source_parse_expression(fe, cs, &p);
            if (cs->has_error) return 0;
            source_emit_int_conversion(cs, ix_type);
            source_skip_space(&p);
            if (*p != ')') {
                bc_set_error(cs, "Expected ')' for struct member array index");
                return 0;
            }
            p++;

            int elem_sz;
            if (m_type == T_STRUCT) {
                if (m_size < 0 || m_size >= g_structcnt || g_structtbl[m_size] == NULL) {
                    bc_set_error(cs, "Invalid nested struct type");
                    return 0;
                }
                elem_sz = g_structtbl[m_size]->total_size;
            } else if (m_type == T_STR) {
                elem_sz = m_size + 1;
            } else {
                elem_sz = m_size;
            }
            nested_off[nseg] = accum_off + m_offset;
            nested_stride[nseg] = elem_sz;
            nseg++;
            accum_off = 0;
        } else {
            accum_off += m_offset;
            if (m_dims[0] != 0 && m_type != T_STRUCT) {
                bc_set_error(cs, "Array member requires index");
                return 0;
            }
        }

        // Decide: continue descending, or stop here?  Leave the '.' in place —
        // the iter-start block at the top of the loop consumes it.
        int more = 0;
        if (dtp_rem > 0 && *dtp == '.') {
            more = 1;
        } else {
            const char * q = p;
            source_skip_space(&q);
            if (*q == '.') {
                p = q;
                more = 1;
            }
        }

        if (more) {
            if (m_type != T_STRUCT) {
                bc_set_error(cs, "Not a nested structure");
                return 0;
            }
            current_struct_idx = m_size;
            continue;
        }

        // Terminal.
        if (m_type == T_STRUCT) {
            bc_set_error(cs, "Whole-struct read/write not yet supported");
            return 0;
        }
        term_type = m_type;
        term_size = m_size;
        break;
    }

    *pp = p;
    *leaf_type = term_type;
    *leaf_size = term_size;
    *nested_nseg = nseg;
    if (nseg == 0) {
        *scalar_total_offset = accum_off;
        *final_offset = 0;
    } else {
        *scalar_total_offset = 0;
        *final_offset = accum_off;
    }
    return 1;
}

// Emit the right load opcode for a struct chain.  `slot` is the base slot,
// outer_ndim is the number of outer-array indices already on the stack (0 if
// outer is a scalar struct).  Returns the terminal member type on success.
static uint8_t source_emit_struct_chain_load(BCSourceFrontend * fe, BCCompiler * cs,
                                             uint16_t slot, int outer_ndim,
                                             const char * dotted_tail, int dotted_tail_len,
                                             const char ** pp) {
    int sidx = cs->slots[slot].struct_idx;
    if (sidx < 0 || sidx >= g_structcnt || g_structtbl[sidx] == NULL) {
        bc_set_error(cs, "Invalid struct type on slot");
        return 0;
    }
    int leaf_type = 0, leaf_size = 0, nseg = 0;
    int nested_off[CHAIN_MAX_NESTED];
    int nested_stride[CHAIN_MAX_NESTED];
    int scalar_off = 0, final_off = 0;
    if (!source_walk_struct_tail(fe, cs, sidx, dotted_tail, dotted_tail_len,
                                 pp, &leaf_type, &leaf_size, &nseg,
                                 nested_off, nested_stride,
                                 &scalar_off, &final_off))
        return 0;

    if (nseg == 0 && outer_ndim == 0) {
        uint8_t op = (leaf_type == T_INT) ? OP_LOAD_STRUCT_FIELD_I : (leaf_type == T_NBR) ? OP_LOAD_STRUCT_FIELD_F
                                                                                          : OP_LOAD_STRUCT_FIELD_S;
        bc_emit_byte(cs, op);
        bc_emit_u16(cs, slot);
        bc_emit_u16(cs, (uint16_t)scalar_off);
        return (uint8_t)leaf_type;
    }

    if (nseg == 0) {
        // Outer indexing only — ELEM opcode.
        int elem_size = g_structtbl[sidx]->total_size;
        uint8_t op = (leaf_type == T_INT) ? OP_LOAD_STRUCT_ELEM_I : (leaf_type == T_NBR) ? OP_LOAD_STRUCT_ELEM_F
                                                                                         : OP_LOAD_STRUCT_ELEM_S;
        bc_emit_byte(cs, op);
        bc_emit_u16(cs, slot);
        bc_emit_u16(cs, (uint16_t)scalar_off);
        bc_emit_u16(cs, (uint16_t)elem_size);
        bc_emit_byte(cs, (uint8_t)outer_ndim);
        return (uint8_t)leaf_type;
    }

    // Nested: NESTED opcode.
    int outer_stride = g_structtbl[sidx]->total_size;
    uint8_t op = (leaf_type == T_INT) ? OP_LOAD_STRUCT_NESTED_I : (leaf_type == T_NBR) ? OP_LOAD_STRUCT_NESTED_F
                                                                                       : OP_LOAD_STRUCT_NESTED_S;
    bc_emit_byte(cs, op);
    bc_emit_u16(cs, slot);
    bc_emit_byte(cs, (uint8_t)outer_ndim);
    bc_emit_byte(cs, (uint8_t)nseg);
    bc_emit_u16(cs, (uint16_t)outer_stride);
    for (int i = 0; i < nseg; i++) {
        bc_emit_u16(cs, (uint16_t)nested_off[i]);
        bc_emit_u16(cs, (uint16_t)nested_stride[i]);
    }
    bc_emit_u16(cs, (uint16_t)final_off);
    return (uint8_t)leaf_type;
}

// Emit the right store opcode.  Caller emits the RHS expression AFTER the
// indices so the value is on the top of stack (nested/outer indices below it).
// NOTE: the walker emits index expressions while executing; callers must
// therefore invoke this walker BEFORE evaluating the RHS.
static int source_emit_struct_chain_store(BCSourceFrontend * fe, BCCompiler * cs,
                                          uint16_t slot, int outer_ndim,
                                          const char * dotted_tail, int dotted_tail_len,
                                          const char ** pp,
                                          int * leaf_type_out, int * leaf_size_out,
                                          int * scalar_off_out, int * final_off_out,
                                          int * nseg_out,
                                          int nested_off_out[CHAIN_MAX_NESTED],
                                          int nested_stride_out[CHAIN_MAX_NESTED]) {
    int sidx = cs->slots[slot].struct_idx;
    if (sidx < 0 || sidx >= g_structcnt || g_structtbl[sidx] == NULL) {
        bc_set_error(cs, "Invalid struct type on slot");
        return 0;
    }
    int leaf_type = 0, leaf_size = 0, nseg = 0;
    int scalar_off = 0, final_off = 0;
    if (!source_walk_struct_tail(fe, cs, sidx, dotted_tail, dotted_tail_len,
                                 pp, &leaf_type, &leaf_size, &nseg,
                                 nested_off_out, nested_stride_out,
                                 &scalar_off, &final_off))
        return 0;
    *leaf_type_out = leaf_type;
    *leaf_size_out = leaf_size;
    *scalar_off_out = scalar_off;
    *final_off_out = final_off;
    *nseg_out = nseg;
    (void)outer_ndim; // stored by caller when emitting opcode
    (void)slot;
    return 1;
}

// Finalise the store opcode emission after the RHS expression has been parsed
// and pushed to the stack.
static void source_emit_struct_chain_store_finish(BCCompiler * cs, uint16_t slot,
                                                  int outer_ndim, int leaf_type,
                                                  int leaf_size, int scalar_off,
                                                  int final_off, int nseg,
                                                  const int * nested_off,
                                                  const int * nested_stride) {
    if (nseg == 0 && outer_ndim == 0) {
        uint8_t op = (leaf_type == T_INT) ? OP_STORE_STRUCT_FIELD_I : (leaf_type == T_NBR) ? OP_STORE_STRUCT_FIELD_F
                                                                                           : OP_STORE_STRUCT_FIELD_S;
        bc_emit_byte(cs, op);
        bc_emit_u16(cs, slot);
        bc_emit_u16(cs, (uint16_t)scalar_off);
        if (op == OP_STORE_STRUCT_FIELD_S) bc_emit_u16(cs, (uint16_t)leaf_size);
        return;
    }
    int sidx = cs->slots[slot].struct_idx;
    int outer_stride = g_structtbl[sidx]->total_size;
    if (nseg == 0) {
        uint8_t op = (leaf_type == T_INT) ? OP_STORE_STRUCT_ELEM_I : (leaf_type == T_NBR) ? OP_STORE_STRUCT_ELEM_F
                                                                                          : OP_STORE_STRUCT_ELEM_S;
        bc_emit_byte(cs, op);
        bc_emit_u16(cs, slot);
        bc_emit_u16(cs, (uint16_t)scalar_off);
        bc_emit_u16(cs, (uint16_t)outer_stride);
        bc_emit_byte(cs, (uint8_t)outer_ndim);
        if (op == OP_STORE_STRUCT_ELEM_S) bc_emit_u16(cs, (uint16_t)leaf_size);
        return;
    }
    uint8_t op = (leaf_type == T_INT) ? OP_STORE_STRUCT_NESTED_I : (leaf_type == T_NBR) ? OP_STORE_STRUCT_NESTED_F
                                                                                        : OP_STORE_STRUCT_NESTED_S;
    bc_emit_byte(cs, op);
    bc_emit_u16(cs, slot);
    bc_emit_byte(cs, (uint8_t)outer_ndim);
    bc_emit_byte(cs, (uint8_t)nseg);
    bc_emit_u16(cs, (uint16_t)outer_stride);
    for (int i = 0; i < nseg; i++) {
        bc_emit_u16(cs, (uint16_t)nested_off[i]);
        bc_emit_u16(cs, (uint16_t)nested_stride[i]);
    }
    bc_emit_u16(cs, (uint16_t)final_off);
    if (op == OP_STORE_STRUCT_NESTED_S) bc_emit_u16(cs, (uint16_t)leaf_size);
}

// Load-side entry for the scalar-dot path: name contains `.`, no outer indices.
static int source_try_emit_struct_field_load(BCSourceFrontend * fe, BCCompiler * cs,
                                             const char * name, int name_len,
                                             const char ** pp, uint8_t * type_out) {
    const char * dot = memchr(name, '.', name_len);
    if (!dot) return 0;
    int baselen = (int)(dot - name);
    if (baselen == 0) return 0;
    uint16_t slot = bc_find_slot_any_type(cs, name, baselen);
    if (slot == 0xFFFF) return 0;
    if (cs->slots[slot].type != T_STRUCT) return 0;

    int tail_len = name_len - baselen - 1;
    uint8_t t = source_emit_struct_chain_load(fe, cs, slot, /*outer_ndim=*/0,
                                              dot + 1, tail_len, pp);
    if (cs->has_error) return 1;
    *type_out = t;
    return 1;
}

// Store-side entry for the scalar-dot path.  Caller has not yet parsed the RHS;
// this walker emits index expressions first, then caller parses RHS, then the
// caller calls the _finish helper.  Returns 2 on walker success, 1 on error
// already reported, 0 if not a struct reference.
static int source_try_begin_struct_field_store(BCSourceFrontend * fe, BCCompiler * cs,
                                               const char * name, int name_len,
                                               const char ** pp,
                                               uint16_t * slot_out,
                                               int * leaf_type_out, int * leaf_size_out,
                                               int * scalar_off_out, int * final_off_out,
                                               int * nseg_out,
                                               int nested_off_out[CHAIN_MAX_NESTED],
                                               int nested_stride_out[CHAIN_MAX_NESTED]) {
    const char * dot = memchr(name, '.', name_len);
    if (!dot) return 0;
    int baselen = (int)(dot - name);
    if (baselen == 0) return 0;
    uint16_t slot = bc_find_slot_any_type(cs, name, baselen);
    if (slot == 0xFFFF) return 0;
    if (cs->slots[slot].type != T_STRUCT) return 0;

    int tail_len = name_len - baselen - 1;
    if (!source_emit_struct_chain_store(fe, cs, slot, /*outer_ndim=*/0,
                                        dot + 1, tail_len, pp,
                                        leaf_type_out, leaf_size_out,
                                        scalar_off_out, final_off_out,
                                        nseg_out, nested_off_out, nested_stride_out))
        return 1;
    *slot_out = slot;
    return 2;
}

/* True if `name` is a built-in command keyword. At statement start a command
 * word is always the command (the interpreter tokenises it as such), even if a
 * variable or sub of the same name exists — so the VM must hand such a statement
 * to the interpreter rather than treat it as an assignment or user-sub call.
 * (PicoMite User Manual: a variable/label name must not be the same as a
 * command or function.) */
static int source_name_is_command(const char * name, int name_len) {
    if (name_len <= 0) return 0;
    for (int i = 0; i < CommandTableSize - 1; i++) {
        const char * n = (const char *)commandtbl[i].name;
        if ((int)strlen(n) == name_len && strncasecmp(n, name, (size_t)name_len) == 0)
            return 1;
    }
    return 0;
}

/* An actual or implied END: SUB MM.END runs first when the program has one
 * (but not from inside MM.END itself, where END just ends). */
static void source_emit_end(BCCompiler * cs) {
    int idx = bc_find_subfun(cs, "MM.END", 6);
    if (idx >= 0 && idx != cs->current_subfun && cs->subfuns[idx].return_type == 0 &&
        !cs->subfuns[idx].bridged) {
        bc_emit_byte(cs, OP_CALL_SUB);
        bc_emit_u16(cs, (uint16_t)idx);
        bc_emit_byte(cs, 0);
    }
    bc_emit_byte(cs, OP_END);
}

/* A command whose token carries its '(' (MID$(, BYTE(, PIN(, MAP( ...): an
 * assignment form, NAME(args) = value. The name includes any type suffix. */
static int source_name_is_bracket_command(const char * name, int name_len) {
    if (name_len <= 0) return 0;
    for (int i = 0; i < CommandTableSize - 1; i++) {
        const char * n = (const char *)commandtbl[i].name;
        if ((int)strlen(n) == name_len + 1 && n[name_len] == '(' &&
            strncasecmp(n, name, (size_t)name_len) == 0)
            return 1;
    }
    return 0;
}

static uint16_t source_resolve_global(BCCompiler * cs, const char * name, int name_len,
                                      uint8_t type, int create) {
    uint16_t slot = bc_find_slot(cs, name, name_len);
    if (slot != 0xFFFF) return slot;
    if (!create) return 0xFFFF;
    if (type == 0) {
        bc_set_error(cs, "Variable type not specified"); // (OPTION DEFAULT NONE)
        return 0xFFFF;
    }
    return bc_add_slot(cs, name, name_len, type, 0);
}

/* ERASE: its names are no longer declared, and a DIM after it declares them again */
static void source_note_erase(BCCompiler * cs, const char * p) {
    while (1) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t suffix = 0;
        source_skip_space(&p);
        if (!source_parse_varname(&p, name, &name_len, &suffix)) return;
        uint16_t slot = bc_find_slot_any_type(cs, name, name_len);
        if (slot != 0xFFFF) cs->slots[slot].dimmed = 0;
        source_skip_space(&p);
        if (*p == '(') {
            p++;
            source_skip_space(&p);
            if (*p == ')') p++;
            source_skip_space(&p);
        }
        if (*p != ',') return;
        p++;
    }
}

/* DIM, CONST and the declaration pass (source_declare_pass) declare a
 * global. As the interpreter's DIM finds, a name already declared is
 * "already declared", except that the DIM the pass declared declares it
 * again when it compiles. A name an earlier line used without declaring it
 * keeps the type that line was compiled with, so it must be the same. */
static uint16_t source_declare_global(BCCompiler * cs, const char * name, int name_len, uint8_t type, int implied,
                                      int is_array, int from_pass) {
    uint16_t slot = bc_find_slot_any_type(cs, name, name_len);
    if (slot != 0xFFFF) {
        BCSlot * s = &cs->slots[slot];
        if (s->dimmed == 2 && !from_pass) {
            s->dimmed = 1;
            return slot;
        }
        /* the pass's second DIM of a name follows an ERASE, which the
         * compile sees; it leaves the name to the compile */
        if (from_pass) return s->type == type ? slot : 0xFFFF;
        if (s->dimmed) {
            bc_set_error(cs, "%.*s already declared", name_len, name);
            return 0xFFFF;
        }
        if (s->type != type) {
            uint8_t suffix;
            int base_len = bc_name_base(name, name_len, &suffix);
            char up[MAXVARLEN + 1];
            for (int i = 0; i < base_len && i < MAXVARLEN; i++) up[i] = (char)toupper((unsigned char)name[i]);
            up[base_len < MAXVARLEN ? base_len : MAXVARLEN] = 0;
            bc_set_error(cs, "%s Different type already declared", up);
            return 0xFFFF;
        }
    } else {
        if (type == 0) {
            bc_set_error(cs, "Variable type not specified"); // (OPTION DEFAULT NONE)
            return 0xFFFF;
        }
        slot = bc_add_slot(cs, name, name_len, type, 0);
        if (slot == 0xFFFF) return slot;
    }
    cs->slots[slot].implied = (uint8_t)implied;
    cs->slots[slot].dimmed = from_pass ? 2 : 1;
    if (is_array) bc_slot_make_array(cs, slot);
    return slot;
}

static uint16_t source_resolve_var(BCCompiler * cs, const char * name, int name_len,
                                   uint8_t type, int create, int * is_local) {
    *is_local = 0;
    if (cs->current_subfun >= 0) {
        int loc = bc_find_local(cs, name, name_len);
        if (loc >= 0) {
            /* STATIC names live in local scope but resolve to a persistent
             * global slot so their value survives across calls. */
            if (cs->locals[loc].is_static) {
                *is_local = 0;
                return cs->locals[loc].static_slot;
            }
            *is_local = 1;
            return (uint16_t)loc;
        }
    }
    return source_resolve_global(cs, name, name_len, type, create);
}

static uint8_t source_default_var_type(BCCompiler * cs, const char * name, int name_len) {
    if (cs->current_subfun >= 0) {
        int loc = bc_find_local(cs, name, name_len);
        if (loc >= 0) return cs->locals[loc].type;
    }
    uint16_t slot = bc_find_slot(cs, name, name_len);
    return slot == 0xFFFF ? bc_default_type(cs) : cs->slots[slot].type;
}

static uint16_t source_alloc_hidden_slot(BCCompiler * cs, uint8_t type) {
    char buf[MAXVARLEN + 1];
    snprintf(buf, sizeof(buf), "#SRC_%u", (unsigned)cs->next_hidden_slot++);
    return bc_add_slot(cs, buf, (int)strlen(buf), type, 0);
}

/* Allocate a hidden local slot (for FOR limit/step inside SUB/FUNCTION) */
static uint16_t source_alloc_hidden_local(BCCompiler * cs, uint8_t type) {
    char buf[MAXVARLEN + 1];
    snprintf(buf, sizeof(buf), "#SRC_%u", (unsigned)cs->next_hidden_slot++);
    int idx = bc_add_local(cs, buf, (int)strlen(buf), type, 0);
    if (idx < 0) return 0;
    return (uint16_t)idx;
}

static int source_color_name(const char * start, const char * end, int * color) {
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
#define SOURCE_RGB_NAME(name, value)                                                       \
    if (end - start == (int)strlen(name) && strncasecmp(start, name, strlen(name)) == 0) { \
        *color = (int)(value);                                                             \
        return 1;                                                                          \
    }
    SOURCE_RGB_NAME("WHITE", WHITE)
    SOURCE_RGB_NAME("YELLOW", YELLOW)
    SOURCE_RGB_NAME("LILAC", LILAC)
    SOURCE_RGB_NAME("BROWN", BROWN)
    SOURCE_RGB_NAME("FUCHSIA", FUCHSIA)
    SOURCE_RGB_NAME("RUST", RUST)
    SOURCE_RGB_NAME("MAGENTA", MAGENTA)
    SOURCE_RGB_NAME("RED", RED)
    SOURCE_RGB_NAME("CYAN", CYAN)
    SOURCE_RGB_NAME("GREEN", GREEN)
    SOURCE_RGB_NAME("CERULEAN", CERULEAN)
    SOURCE_RGB_NAME("MIDGREEN", MIDGREEN)
    SOURCE_RGB_NAME("COBALT", COBALT)
    SOURCE_RGB_NAME("MYRTLE", MYRTLE)
    SOURCE_RGB_NAME("BLUE", BLUE)
    SOURCE_RGB_NAME("BLACK", BLACK)
    SOURCE_RGB_NAME("GRAY", GRAY)
    SOURCE_RGB_NAME("GREY", GRAY)
    SOURCE_RGB_NAME("LIGHTGRAY", LITEGRAY)
    SOURCE_RGB_NAME("LIGHTGREY", LITEGRAY)
    SOURCE_RGB_NAME("ORANGE", ORANGE)
    SOURCE_RGB_NAME("PINK", PINK)
    SOURCE_RGB_NAME("GOLD", GOLD)
    SOURCE_RGB_NAME("SALMON", SALMON)
    SOURCE_RGB_NAME("BEIGE", BEIGE)
#undef SOURCE_RGB_NAME
    return 0;
}

static int source_parse_setpin_mode(const char ** pp, int * mode) {
    const char * p = *pp;
    source_skip_space(&p);
    if (source_keyword(&p, "OFF")) {
        *mode = VM_PIN_MODE_OFF;
    } else if (source_keyword(&p, "DIN")) {
        *mode = VM_PIN_MODE_DIN;
    } else if (source_keyword(&p, "DOUT")) {
        *mode = VM_PIN_MODE_DOUT;
    } else if (source_keyword(&p, "ARAW")) {
        *mode = VM_PIN_MODE_ARAW;
    } else if (source_keyword(&p, "PWM0A")) {
        *mode = VM_PIN_MODE_PWM0A;
    } else if (source_keyword(&p, "PWM0B")) {
        *mode = VM_PIN_MODE_PWM0B;
    } else if (source_keyword(&p, "PWM1A")) {
        *mode = VM_PIN_MODE_PWM1A;
    } else if (source_keyword(&p, "PWM1B")) {
        *mode = VM_PIN_MODE_PWM1B;
    } else if (source_keyword(&p, "PWM2A")) {
        *mode = VM_PIN_MODE_PWM2A;
    } else if (source_keyword(&p, "PWM2B")) {
        *mode = VM_PIN_MODE_PWM2B;
    } else if (source_keyword(&p, "PWM3A")) {
        *mode = VM_PIN_MODE_PWM3A;
    } else if (source_keyword(&p, "PWM3B")) {
        *mode = VM_PIN_MODE_PWM3B;
    } else if (source_keyword(&p, "PWM4A")) {
        *mode = VM_PIN_MODE_PWM4A;
    } else if (source_keyword(&p, "PWM4B")) {
        *mode = VM_PIN_MODE_PWM4B;
    } else if (source_keyword(&p, "PWM5A")) {
        *mode = VM_PIN_MODE_PWM5A;
    } else if (source_keyword(&p, "PWM5B")) {
        *mode = VM_PIN_MODE_PWM5B;
    } else if (source_keyword(&p, "PWM6A")) {
        *mode = VM_PIN_MODE_PWM6A;
    } else if (source_keyword(&p, "PWM6B")) {
        *mode = VM_PIN_MODE_PWM6B;
    } else if (source_keyword(&p, "PWM7A")) {
        *mode = VM_PIN_MODE_PWM7A;
    } else if (source_keyword(&p, "PWM7B")) {
        *mode = VM_PIN_MODE_PWM7B;
        /* PWM8A..PWM11B are rp2350-only hardware slices; the keywords are
     * always accepted so parser / FRUN are portable, but VM setpin
     * errors on rp2040 if the program actually drives them. */
    } else if (source_keyword(&p, "PWM8A")) {
        *mode = VM_PIN_MODE_PWM8A;
    } else if (source_keyword(&p, "PWM8B")) {
        *mode = VM_PIN_MODE_PWM8B;
    } else if (source_keyword(&p, "PWM9A")) {
        *mode = VM_PIN_MODE_PWM9A;
    } else if (source_keyword(&p, "PWM9B")) {
        *mode = VM_PIN_MODE_PWM9B;
    } else if (source_keyword(&p, "PWM10A")) {
        *mode = VM_PIN_MODE_PWM10A;
    } else if (source_keyword(&p, "PWM10B")) {
        *mode = VM_PIN_MODE_PWM10B;
    } else if (source_keyword(&p, "PWM11A")) {
        *mode = VM_PIN_MODE_PWM11A;
    } else if (source_keyword(&p, "PWM11B")) {
        *mode = VM_PIN_MODE_PWM11B;
    } else if (source_keyword(&p, "PWM")) {
        *mode = -1;
    } else if (*p == '0' && !isnamechar((unsigned char)p[1])) {
        *mode = VM_PIN_MODE_OFF;
        p++;
    } else {
        return 0;
    }
    *pp = p;
    return 1;
}

static int source_try_emit_gp_pin(BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (strncasecmp(p, "GP", 2) != 0 || !isdigit((unsigned char)p[2]))
        return 0;

    const char * digits = p + 2;
    char * end = NULL;
    long gpio = strtol(digits, &end, 10);
    if (end == digits || isnamechar((unsigned char)*end))
        return 0;

    bc_emit_byte(cs, OP_PUSH_INT);
    bc_emit_i64(cs, -(int64_t)gpio - 1);
    *pp = end;
    return 1;
}

static void source_compile_pin_operand(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    if (source_try_emit_gp_pin(cs, pp))
        return;
    uint8_t type = source_parse_expression(fe, cs, pp);
    source_emit_int_conversion(cs, type);
}

static void source_emit_store_converted(BCCompiler * cs, uint16_t slot,
                                        uint8_t vtype, uint8_t etype,
                                        int is_local) {
    if ((vtype & T_INT) && (etype & T_NBR))
        bc_emit_byte(cs, OP_CVT_F2I);
    else if ((vtype & T_NBR) && (etype & T_INT))
        bc_emit_byte(cs, OP_CVT_I2F);
    bc_emit_store_var(cs, slot, vtype, is_local);
}

static void source_emit_default_store(BCCompiler * cs, uint16_t slot, uint8_t vtype,
                                      int is_local) {
    if (vtype == T_STR) {
        uint16_t idx = bc_add_constant_string(cs, (const uint8_t *)"", 0);
        bc_emit_byte(cs, OP_PUSH_STR);
        bc_emit_u16(cs, idx);
        bc_emit_store_var(cs, slot, vtype, is_local);
    } else {
        bc_emit_byte(cs, OP_PUSH_ZERO);
        source_emit_store_converted(cs, slot, vtype, T_INT, is_local);
    }
}

static void source_emit_int_conversion(BCCompiler * cs, uint8_t type) {
    if (type == T_NBR)
        bc_emit_byte(cs, OP_CVT_F2I);
    else if (type == BC_T_NUM)
        bc_emit_byte(cs, OP_TO_I);
    else if (type != T_INT)
        bc_set_error(cs, "Expected numeric expression");
}

static void source_emit_float_conversion(BCCompiler * cs, uint8_t type) {
    if (type == T_INT)
        bc_emit_byte(cs, OP_CVT_I2F);
    else if (type == BC_T_NUM)
        bc_emit_byte(cs, OP_TO_F);
    else if (type != T_NBR)
        bc_set_error(cs, "Expected numeric expression");
}

static int source_expect_char(BCCompiler * cs, const char ** pp, char ch, const char * msg) {
    const char * p = *pp;
    source_skip_space(&p);
    if (*p != ch) {
        bc_set_error(cs, "%s", msg);
        *pp = p;
        return 0;
    }
    *pp = p + 1;
    return 1;
}

static int source_name_eq(const char * name, int name_len, const char * want) {
    int want_len = (int)strlen(want);
    return name_len == want_len && strncasecmp(name, want, want_len) == 0;
}

/* Number of commas at the top level of an argument list that starts just
 * after its opening parenthesis. */
static int source_top_level_commas(const char * p) {
    int depth = 0, commas = 0;
    for (; *p; p++) {
        if (*p == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (!*p) break;
        } else if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            if (depth-- == 0) break;
        } else if (*p == ',' && depth == 0) {
            commas++;
        }
    }
    return commas;
}

/* Upper-cased leading keyword of a bridged function's argument list. */
static void source_bridge_first_word(const char * args, char * out, int out_size) {
    int n = 0;
    while (*args == ' ' || *args == '\t') args++;
    while (n < out_size - 1 && (isalnum((unsigned char)*args) || *args == '_'))
        out[n++] = (char)toupper((unsigned char)*args++);
    out[n] = 0;
}

static int source_word_in(const char * word, const char * const * list) {
    for (; *list; list++)
        if (strcmp(word, *list) == 0) return 1;
    return 0;
}

/* Result type of a bridged function whose token-table entry allows more than
 * one type: the interpreter decides at run time, the VM needs it now.  The
 * type follows from the sub-function keyword, the called function, or the
 * assignment target.  Returns 0 when the entry has a single type or the
 * function is not one of these. */
static uint8_t source_bridge_result_type(BCCompiler * cs, const char * name, int name_len,
                                         const char * name_src, const char * args,
                                         uint8_t tok_flags) {
    int ntypes = !!(tok_flags & T_NBR) + !!(tok_flags & T_INT) + !!(tok_flags & T_STR);
    if (ntypes < 2) return 0;
    char word[16];
    source_bridge_first_word(args, word, sizeof(word));

    if (source_name_eq(name, name_len, "MATH")) {
        static const char * const cplx_real[] = {"C_REAL", "C_IMAG", "C_MOD", "C_PHASE", "C_CARG", NULL};
        static const char * const ints[] = {"CRC8", "CRC12", "CRC16", "CRC32", "CROSSING", "BASE64", NULL};
        if (word[0] == 'C' && word[1] == '_') return source_word_in(word, cplx_real) ? T_NBR : T_INT;
        return source_word_in(word, ints) ? T_INT : T_NBR;
    }
    if (source_name_eq(name, name_len, "STR2BIN")) {
        static const char * const flts[] = {"SINGLE", "DOUBLE", NULL};
        return source_word_in(word, flts) ? T_NBR : T_INT;
    }
    if (source_name_eq(name, name_len, "SPRITE")) {
        static const char * const flts[] = {"V", "D", NULL};
        return source_word_in(word, flts) ? T_NBR : T_INT;
    }
    if (source_name_eq(name, name_len, "PEEK")) return strcmp(word, "FLOAT") == 0 ? T_NBR : T_INT;
    if (source_name_eq(name, name_len, "GPS")) {
        static const char * const strs[] = {"TIME", "DATE", NULL};
        static const char * const flts[] = {"LATITUDE", "LONGITUDE", "SPEED", "TRACK",
                                            "ALTITUDE", "DOP", "GEOID", NULL};
        if (source_word_in(word, strs)) return T_STR;
        return source_word_in(word, flts) ? T_NBR : T_INT;
    }
    if (source_name_eq(name, name_len, "CALL") || source_name_eq(name, name_len, "EVAL")) {
        if (source_name_eq(name, name_len, "CALL")) {
            /* CALL("name", ...) with a literal name has the function's type. */
            const char * q = args;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '"') {
                const char * lit = ++q;
                while (*q && *q != '"') q++;
                int lit_len = (int)(q - lit);
                if (*q == '"') q++;
                while (*q == ' ' || *q == '\t') q++;
                if (lit_len > 0 && (*q == ',' || *q == ')')) {
                    int sf_len = lit_len;
                    char last = lit[lit_len - 1];
                    if (last == '$' || last == '%' || last == '!') sf_len--;
                    int sf_idx = bc_find_subfun(cs, lit, sf_len);
                    if (sf_idx >= 0 && cs->subfuns[sf_idx].return_type != 0)
                        return cs->subfuns[sf_idx].return_type;
                }
            }
        }
        if (name_src == source_rhs_start && source_rhs_type != 0) {
            /* The call is the whole right-hand side: check nothing follows
             * its closing parenthesis. */
            int depth = 1;
            const char * q = args;
            while (*q && depth > 0) {
                if (*q == '"') {
                    q++;
                    while (*q && *q != '"') q++;
                    if (*q) q++;
                    continue;
                }
                if (*q == '(') depth++;
                if (*q == ')') depth--;
                q++;
            }
            while (*q == ' ' || *q == '\t') q++;
            if (depth == 0 && (*q == 0 || *q == ':' || *q == '\'')) return source_rhs_type;
        }
        return T_NBR;
    }
    return 0;
}

// Parses an `AS <type>` clause.  Returns T_INT / T_NBR / T_STR / T_STRUCT and
// sets *struct_idx_out (−1 unless type is T_STRUCT).  Returns 0 if no `AS` is
// present or the name after `AS` doesn't resolve to a known type — the caller
// then falls back to the slot's default.  Struct names come from g_structtbl,
// populated by PrepareProgramExt before the compiler runs, so a recognized
// type name here is guaranteed stable at runtime.
static uint8_t source_parse_as_type_clause_ex(const char ** pp, int * struct_idx_out) {
    const char * p = *pp;
    *struct_idx_out = -1;
    source_skip_space(&p);
    if (!source_keyword(&p, "AS")) return 0;
    source_skip_space(&p);

    uint8_t type = 0;
    if (strncasecmp(p, "INTEGER", 7) == 0 && !isnamechar((unsigned char)p[7])) {
        type = T_INT;
        p += 7;
    } else if (strncasecmp(p, "FLOAT", 5) == 0 && !isnamechar((unsigned char)p[5])) {
        type = T_NBR;
        p += 5;
    } else if (strncasecmp(p, "STRING", 6) == 0 && !isnamechar((unsigned char)p[6])) {
        type = T_STR;
        p += 6;
    } else if (isnamestart((unsigned char)*p)) {
        int sidx = FindStructType((unsigned char *)p);
        if (sidx < 0) return 0;
        type = T_STRUCT;
        *struct_idx_out = sidx;
        while (isnamechar((unsigned char)*p)) p++;
    } else {
        return 0;
    }

    *pp = p;
    return type;
}

static uint8_t source_parse_as_type_clause(const char ** pp) {
    int ignored;
    return source_parse_as_type_clause_ex(pp, &ignored);
}

static uint8_t source_compile_rgb_call(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (*p != '(') {
        bc_set_error(cs, "Expected '(' after RGB");
        *pp = p;
        return 0;
    }
    p++;

    const char * arg_start = p;
    int depth = 1;
    int comma_count = 0;
    const char * arg_end = NULL;
    const char * scan = p;
    while (*scan && depth > 0) {
        if (*scan == '"') {
            scan++;
            while (*scan && *scan != '"') scan++;
        } else if (*scan == '(') {
            depth++;
        } else if (*scan == ')') {
            depth--;
            if (depth == 0) {
                arg_end = scan;
                break;
            }
        } else if (*scan == ',' && depth == 1) {
            comma_count++;
        }
        if (*scan) scan++;
    }
    if (!arg_end) {
        bc_set_error(cs, "Expected ')' after RGB");
        *pp = p;
        return 0;
    }

    if (comma_count == 0) {
        int color = 0;
        if (!source_color_name(arg_start, arg_end, &color)) {
            bc_set_error(cs, "Unknown RGB colour name");
            *pp = p;
            return 0;
        }
        bc_emit_byte(cs, OP_PUSH_INT);
        bc_emit_i64(cs, color);
        *pp = arg_end + 1;
        return T_INT;
    }

    if (comma_count != 2) {
        bc_set_error(cs, "RGB requires one colour name or three components");
        *pp = p;
        return 0;
    }

    uint8_t type = source_parse_expression(fe, cs, &p);
    source_emit_int_conversion(cs, type);
    source_skip_space(&p);
    if (*p != ',') {
        bc_set_error(cs, "Expected ',' in RGB");
        *pp = p;
        return 0;
    }
    p++;

    type = source_parse_expression(fe, cs, &p);
    source_emit_int_conversion(cs, type);
    source_skip_space(&p);
    if (*p != ',') {
        bc_set_error(cs, "Expected ',' in RGB");
        *pp = p;
        return 0;
    }
    p++;

    type = source_parse_expression(fe, cs, &p);
    source_emit_int_conversion(cs, type);
    source_skip_space(&p);
    if (*p != ')') {
        bc_set_error(cs, "Expected ')' after RGB");
        *pp = p;
        return 0;
    }
    bc_emit_byte(cs, OP_SYSCALL);
    bc_emit_u16(cs, BC_SYS_GFX_RGB);
    bc_emit_byte(cs, 3);
    bc_emit_byte(cs, 0);
    *pp = p + 1;
    return T_INT;
}

static int source_parse_array_indices(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (*p != '(') {
        bc_set_error(cs, "Expected '(' for array access");
        *pp = p;
        return 0;
    }
    p++;
    source_skip_space(&p);
    if (*p == ')') {
        *pp = p + 1;
        return 0;
    }

    int ndim = 0;
    while (!cs->has_error) {
        uint8_t itype = source_parse_expression(fe, cs, &p);
        source_emit_int_conversion(cs, itype);
        ndim++;
        source_skip_space(&p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == ')') {
            p++;
            break;
        }
        bc_set_error(cs, "Expected ',' or ')' in array access");
        break;
    }

    *pp = p;
    return ndim;
}

static void source_emit_load_array(BCCompiler * cs, uint16_t slot, uint8_t type,
                                   int is_local, int ndim) {
    uint8_t op;
    if (is_local) {
        op = (type == T_INT) ? OP_LOAD_LOCAL_ARR_I : (type == T_STR) ? OP_LOAD_LOCAL_ARR_S
                                                                     : OP_LOAD_LOCAL_ARR_F;
    } else {
        op = (type == T_INT) ? OP_LOAD_ARR_I : (type == T_STR) ? OP_LOAD_ARR_S
                                                               : OP_LOAD_ARR_F;
    }
    bc_emit_byte(cs, op);
    bc_emit_u16(cs, slot);
    bc_emit_byte(cs, (uint8_t)ndim);
}

static void source_emit_store_array(BCCompiler * cs, uint16_t slot, uint8_t type,
                                    int is_local, int ndim) {
    uint8_t op;
    if (is_local) {
        op = (type == T_INT) ? OP_STORE_LOCAL_ARR_I : (type == T_STR) ? OP_STORE_LOCAL_ARR_S
                                                                      : OP_STORE_LOCAL_ARR_F;
    } else {
        op = (type == T_INT) ? OP_STORE_ARR_I : (type == T_STR) ? OP_STORE_ARR_S
                                                                : OP_STORE_ARR_F;
    }
    bc_emit_byte(cs, op);
    bc_emit_u16(cs, slot);
    bc_emit_byte(cs, (uint8_t)ndim);
}

/* Decode OPTION ESCAPE backslash sequences in the string literal [s, end) into
 * out. Mirrors the interpreter's evaluator (MMBasic.c). Returns byte count. A
 * \000 / \&00 escape (an embedded NUL) is an error in both engines. */
static int source_decode_escapes(BCCompiler * cs, const char * s, const char * end,
                                 char * out, int out_cap) {
    int n = 0;
    while (s < end && n < out_cap - 1) {
        if (*s == '\\' && (end - s) > 1) {
            if ((end - s) > 3 && isdigit((unsigned char)s[1]) &&
                isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
                int v = (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
                if (v == 0) {
                    bc_set_error(cs, "Null character in escape sequence - use CHR$(0)");
                    return n;
                }
                out[n++] = (char)v;
                s += 4;
                continue;
            }
            char c = s[1];
            s += 2;
            switch (c) {
            case '\\':
                out[n++] = '\\';
                break;
            case 'a':
                out[n++] = '\a';
                break;
            case 'b':
                out[n++] = '\b';
                break;
            case 'e':
                out[n++] = 0x1b;
                break;
            case 'f':
                out[n++] = '\f';
                break;
            case 'n':
                out[n++] = '\n';
                break;
            case 'q':
                out[n++] = '"';
                break;
            case 'r':
                out[n++] = '\r';
                break;
            case 't':
                out[n++] = '\t';
                break;
            case 'v':
                out[n++] = '\v';
                break;
            case '&':
                if ((end - s) >= 2 && isxdigit((unsigned char)s[0]) && isxdigit((unsigned char)s[1])) {
                    int hi = mytoupper(s[0]) >= 'A' ? mytoupper(s[0]) - 'A' + 10 : s[0] - '0';
                    int lo = mytoupper(s[1]) >= 'A' ? mytoupper(s[1]) - 'A' + 10 : s[1] - '0';
                    int v = (hi << 4) | lo;
                    if (v == 0) {
                        bc_set_error(cs, "Null character in escape sequence - use CHR$(0)");
                        return n;
                    }
                    out[n++] = (char)v;
                    s += 2;
                } else {
                    out[n++] = 'x';
                }
                break;
            default:
                out[n++] = c;
                break;
            }
            continue;
        }
        out[n++] = *s++;
    }
    return n;
}

/* Emits a bridged interpreter function call whose arguments are the source
 * text between `paren` (the opening '(') and `scan` (just past the matching
 * ')'). The arguments are tokenised here; the interpreter evaluates them. */
static void source_emit_bridge_fun_args(BCCompiler * cs, uint8_t bridge_op, int tok_idx,
                                        const char * paren, const char * scan) {
    uint16_t tok_len = 0;
    unsigned char saved_inpbuf[STRINGSIZE];
    unsigned char saved_tknbuf[STRINGSIZE];

    /* Tokenize the arguments (between parens, exclusive).
     * Prepend "?" so tokenise() enters non-firstnonwhite mode,
     * allowing nested function tokens to be recognized.
     * The "?" tokenizes as a 2-byte PRINT command prefix we skip. */
    char call_text[STRINGSIZE];
    call_text[0] = '?';
    size_t args_len = (size_t)(scan - 1 - (paren + 1)); /* exclude outer ( and ) */
    if (args_len >= STRINGSIZE - 2) args_len = STRINGSIZE - 2;
    memcpy(call_text + 1, paren + 1, args_len);
    call_text[1 + args_len] = 0;

    memcpy(saved_inpbuf, inpbuf, STRINGSIZE);
    memcpy(saved_tknbuf, tknbuf, STRINGSIZE);
    memcpy(inpbuf, call_text, args_len + 2);
    tokenise(1);

    /* tknbuf: PRINT_cmd(2 bytes) + tokenized_args + 0x00
     * Skip the 2-byte PRINT command prefix. */
    unsigned char * tp = tknbuf + 2;
    unsigned char * tp_start = tp;
    while (*tp) {
        if (*tp == T_LINENBR) {
            tp += 3;
            continue;
        }
        tp++;
    }
    tok_len = (uint16_t)(tp - tp_start);

    source_bridge_because_fun(tok_idx);
    bc_note_bridge_site(cs);
    bc_emit_byte(cs, bridge_op);
    bc_emit_u16(cs, (uint16_t)tok_idx);
    bc_emit_u16(cs, tok_len);
    for (uint16_t i = 0; i < tok_len; i++)
        bc_emit_byte(cs, tp_start[i]);

    memcpy(inpbuf, saved_inpbuf, STRINGSIZE);
    memcpy(tknbuf, saved_tknbuf, STRINGSIZE);
}

/* Index of the interpreter function `name` (as spelt in tokentbl, e.g.
 * "MM.Info(") or -1. */
static int source_find_fun_token(const char * name) {
    for (int ti = 0; ti < TokenTableSize - 1; ti++) {
        if (str_equal((const unsigned char *)name, tokentbl[ti].name)) return ti;
    }
    return -1;
}

/* The ')' that closes a call whose arguments start at p, or NULL. */
static const char * source_skip_call_args(const char * p) {
    int depth = 1;
    for (; *p; p++) {
        if (*p == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (!*p) return NULL;
        } else if (*p == '(') {
            depth++;
        } else if (*p == ')' && --depth == 0) {
            return p;
        }
    }
    return NULL;
}

/* The type of MM.INFO(key ...), which fun_info decides by its key. */
static uint8_t source_mm_info_type(const char * args) {
    static const char * const strs[] = {"AUTORUN", "CPUSPEED", "CURRENT", "DEVICE", "DRIVE",
                                        "ERRMSG", "ID", "LINE", "MODIFIED", "PIN", "PATH",
                                        "PLATFORM", "SDCARD", "PLAYING", "SOUND", "TOUCH",
                                        "TRACK", "LCDPANEL", NULL};
    static const char * const option_strs[] = {"AUTORUN", "AUDIO", "AUTOREFRESH", "ANGLE",
                                               "DEFAULT", "KEYBOARD", "EXPLICIT", "CONSOLE",
                                               "SSID", NULL};
    char word[16], word2[16];
    source_bridge_first_word(args, word, sizeof(word));
    const char * q = args;
    while (*q == ' ' || *q == '\t') q++;
    while (isalnum((unsigned char)*q) || *q == '_') q++;
    source_bridge_first_word(q, word2, sizeof(word2));

    if (strcmp(word, "VERSION") == 0 || strcmp(word, "UPTIME") == 0) return T_NBR;
    if (strcmp(word, "OPTION") == 0) return source_word_in(word2, option_strs) ? T_STR : T_INT;
    if (strcmp(word, "BOOT") == 0) return strcmp(word2, "COUNT") == 0 ? T_INT : T_STR;
    if (strcmp(word, "SYSTEM") == 0) return strcmp(word2, "I2C") == 0 ? T_STR : T_INT;
    if (strcmp(word, "TCP") == 0) return strcmp(word2, "PATH") == 0 ? T_STR : T_INT;
    if (strcmp(word, "IP") == 0) return T_STR;
    return source_word_in(word, strs) ? T_STR : T_INT;
}

/* MULSHR( is the built-in unless the program has a SUB, FUNCTION or array of
 * that name, as in the interpreter, where the name has no token. */
static int source_mulshr_is_builtin(BCCompiler * cs, const char * name, int name_len) {
    if (bc_find_subfun(cs, name, name_len) >= 0) return 0;
    int li = bc_find_local_any_type(cs, name, name_len);
    if (li >= 0) return !cs->locals[li].is_array;
    for (uint16_t i = 0; i < cs->slot_count; i++) {
        const char * known = cs->slots[i].name;
        uint8_t suffix;
        if (bc_name_base(known, (int)strlen(known), &suffix) == name_len && strncasecmp(known, name, name_len) == 0)
            return !cs->slots[i].is_array;
    }
    return 1;
}

static uint8_t source_parse_primary(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    if (*p == '"') {
        p++;
        const char * start = p;
        while (*p && *p != '"') p++;
        if (*p != '"') {
            bc_set_error(cs, "Unterminated string literal");
            *pp = p;
            return 0;
        }
        uint16_t idx;
        if (fe->escape_active) {
            char buf[STRINGSIZE + 1];
            int n = source_decode_escapes(cs, start, p, buf, sizeof(buf));
            if (cs->has_error) {
                *pp = p;
                return 0;
            }
            idx = bc_add_constant_string(cs, (const uint8_t *)buf, n);
        } else {
            idx = bc_add_constant_string(cs, (const uint8_t *)start, (int)(p - start));
        }
        bc_emit_byte(cs, OP_PUSH_STR);
        bc_emit_u16(cs, idx);
        *pp = p + 1;
        return T_STR;
    }

    if (*p == '(') {
        p++;
        uint8_t type = source_parse_expression_n(fe, cs, &p);
        source_skip_space(&p);
        if (*p != ')') {
            bc_set_error(cs, "Expected ')'");
            *pp = p;
            return 0;
        }
        *pp = p + 1;
        return type;
    }

    {
        const char * q = p;
        if (source_keyword(&q, "MM.HRES")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_HRES, 0);
            *pp = q;
            return T_INT;
        }
        q = p;
        if (source_keyword(&q, "MM.VRES")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_VRES, 0);
            *pp = q;
            return T_INT;
        }
        /* The other MM.* names are what the tokeniser turns them into:
         * ~(X), with X the name's index in overlaid_functions[]. */
        for (int i = 0; i < MMEND; i++) {
            q = p;
            if (!source_keyword(&q, overlaid_functions[i])) continue;
            int tok_idx = source_find_fun_token("~(");
            if (tok_idx < 0) break;
            char call[4] = {'(', (char)('A' + i), ')', 0};
            uint8_t type = T_INT;
            if (overlaid_functions[i][strlen(overlaid_functions[i]) - 1] == '$')
                type = T_STR;
            else if (i == MMVER || i == MMSUPPLY)
                type = T_NBR;
            source_emit_bridge_fun_args(cs,
                                        type == T_STR   ? OP_BRIDGE_FUN_S
                                        : type == T_NBR ? OP_BRIDGE_FUN_F
                                                        : OP_BRIDGE_FUN_I,
                                        tok_idx, call, call + 3);
            *pp = q;
            return type;
        }
    }

    if (strncasecmp(p, "MM.INFO", 7) == 0) {
        const char * q = p + 7;
        cs->shadow_impure++;
        source_skip_space(&q);
        if (*q != '(') {
            bc_set_error(cs, "Expected '(' after MM.INFO");
            *pp = q;
            return 0;
        }
        const char * info_paren = q;
        q++;
        source_skip_space(&q);
        if (source_keyword(&q, "HRES")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_HRES, 0);
        } else if (source_keyword(&q, "VRES")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_VRES, 0);
        } else if (source_keyword(&q, "FONTWIDTH")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_FONTWIDTH, 0);
        } else if (source_keyword(&q, "FONTHEIGHT")) {
            source_emit_syscall_noaux(cs, BC_SYS_MM_FONTHEIGHT, 0);
        } else if (source_keyword(&q, "LINE")) {
            /* The line the program is on: the line this is compiled from. */
            source_skip_space(&q);
            if (*q != ')') {
                bc_set_error(cs, "Expected ')' after MM.INFO");
                *pp = q;
                return 0;
            }
            char num[12];
            int n = snprintf(num, sizeof(num), "%u", (unsigned)cs->current_line);
            bc_emit_byte(cs, OP_PUSH_STR);
            bc_emit_u16(cs, bc_add_constant_string(cs, (const uint8_t *)num, n));
            *pp = q + 1;
            return T_STR;
        } else if (source_keyword(&q, "COMPILE")) {
            /* The interpreter's fun_info answers this one (a string). */
            source_skip_space(&q);
            int tok_idx = source_find_fun_token("MM.INFO(");
            if (*q != ')' || tok_idx < 0) {
                bc_set_error(cs, "Expected ')' after MM.INFO");
                *pp = q;
                return 0;
            }
            /* asking how much of the program is compiled is not counted */
            char saved_why[sizeof(source_bridge_why)];
            memcpy(saved_why, source_bridge_why, sizeof(saved_why));
            source_emit_bridge_fun_args(cs, OP_BRIDGE_FUN_S, tok_idx, info_paren, q + 1);
            memcpy(source_bridge_why, saved_why, sizeof(saved_why));
            cs->bridges--;
            *pp = q + 1;
            return T_STR;
        } else {
            /* Any other key: the interpreter's fun_info answers it. */
            int tok_idx = source_find_fun_token("MM.INFO(");
            const char * end = source_skip_call_args(q);
            if (!end || tok_idx < 0) {
                bc_set_error(cs, "Expected ')' after MM.INFO");
                *pp = q;
                return 0;
            }
            uint8_t type = source_mm_info_type(q);
            source_emit_bridge_fun_args(cs,
                                        type == T_STR   ? OP_BRIDGE_FUN_S
                                        : type == T_NBR ? OP_BRIDGE_FUN_F
                                                        : OP_BRIDGE_FUN_I,
                                        tok_idx, info_paren, end + 1);
            *pp = end + 1;
            return type;
        }
        source_skip_space(&q);
        if (*q != ')') {
            bc_set_error(cs, "Expected ')' after MM.INFO");
            *pp = q;
            return 0;
        }
        *pp = q + 1;
        return T_INT;
    }

    if (*p == '&') {
        p++;
        int64_t ival = 0;
        char base = (char)toupper((unsigned char)*p++);
        if (base == 'H') {
            if (!isxdigit((unsigned char)*p)) bc_set_error(cs, "Invalid hexadecimal literal");
            while (isxdigit((unsigned char)*p)) {
                int d = toupper((unsigned char)*p) >= 'A' ? toupper((unsigned char)*p) - 'A' + 10
                                                          : *p - '0';
                ival = (ival << 4) | d;
                p++;
            }
        } else if (base == 'O') {
            if (*p < '0' || *p > '7') bc_set_error(cs, "Invalid octal literal");
            while (*p >= '0' && *p <= '7') {
                ival = (ival << 3) | (*p - '0');
                p++;
            }
        } else if (base == 'B') {
            if (*p != '0' && *p != '1') bc_set_error(cs, "Invalid binary literal");
            while (*p == '0' || *p == '1') {
                ival = (ival << 1) | (*p - '0');
                p++;
            }
        } else {
            bc_set_error(cs, "Invalid number base prefix");
        }
        bc_emit_byte(cs, OP_PUSH_INT);
        bc_emit_i64(cs, ival);
        *pp = p;
        return T_INT;
    }

    if (isdigit((unsigned char)*p) || *p == '.') {
        char * end = NULL;
        double v = strtod(p, &end);
        if (end == p) {
            bc_set_error(cs, "Invalid number");
            *pp = p;
            return 0;
        }

        int is_float = 0;
        for (const char * q = p; q < end; q++) {
            if (*q == '.' || *q == 'e' || *q == 'E') {
                is_float = 1;
                break;
            }
        }

        if (is_float) {
            bc_emit_byte(cs, OP_PUSH_FLT);
            bc_emit_f64(cs, (MMFLOAT)v);
            *pp = end;
            return T_NBR;
        }

        bc_emit_byte(cs, OP_PUSH_INT);
        bc_emit_i64(cs, (int64_t)strtoll(p, NULL, 10));
        *pp = end;
        return T_INT;
    }

    if (isnamestart((unsigned char)*p)) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t type = 0;
        const char * name_src = p;
        if (!source_parse_varname(&p, name, &name_len, &type)) {
            bc_set_error(cs, "Expected variable");
            *pp = p;
            return 0;
        }
        uint8_t suffix_type = type;
        if (type == 0) type = source_default_var_type(cs, name, name_len);

        // Struct field read: if `name` is "base.field[.more]" with base a
        // declared T_STRUCT slot, emit the right load opcode.  If base isn't a
        // struct, falls through to normal handling so legacy dotted-name
        // variables still work.  The chain walker also consumes `(idx)` tails
        // in `p` for nested-array members.
        {
            uint8_t ft = 0;
            if (source_try_emit_struct_field_load(fe, cs, name, name_len, &p, &ft)) {
                *pp = p;
                return ft;
            }
        }

        const char * after_name = p;
        source_skip_space(&after_name);
        if (source_name_eq(name, name_len, "INKEY$")) {
            cs->shadow_impure++;
            bc_emit_byte(cs, OP_STR_INKEY);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "DATE$")) {
            cs->shadow_impure++;
            source_emit_syscall_noaux(cs, BC_SYS_DATE_STR, 0);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "TIME$")) {
            cs->shadow_impure++;
            source_emit_syscall_noaux(cs, BC_SYS_TIME_STR, 0);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "TIMER")) {
            cs->shadow_impure++;
            bc_emit_byte(cs, OP_TIMER);
            *pp = p;
            return T_NBR;
        }

        if (source_name_eq(name, name_len, "PI")) {
            bc_emit_byte(cs, OP_MATH_PI);
            *pp = p;
            return T_NBR;
        }

        if (source_name_eq(name, name_len, "RND")) {
            cs->shadow_impure++;
            /* Interpreter's fun_rnd ignores its argument (Functions.c:950):
             * Rnd, Rnd(), Rnd(n) all produce a fresh random in [0,1).
             * Parse the optional arg for shape, then discard with DROP. */
            if (*after_name == '(') {
                p = after_name + 1;
                source_skip_space(&p);
                if (*p == ')') {
                    p++;
                } else {
                    uint8_t arg_type = source_parse_expression(fe, cs, &p);
                    source_emit_float_conversion(cs, arg_type);
                    bc_emit_byte(cs, OP_POP);
                    if (!source_expect_char(cs, &p, ')', "Expected ')' after RND argument")) return 0;
                }
            }
            bc_emit_byte(cs, OP_RND);
            *pp = p;
            return T_NBR;
        }

        if (source_name_eq(name, name_len, "LEN") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type != T_STR) bc_set_error(cs, "LEN requires a string argument");
            if (!source_expect_char(cs, &p, ')', "Expected ')' after LEN")) return 0;
            bc_emit_byte(cs, OP_STR_LEN);
            *pp = p;
            return T_INT;
        }

        if ((source_name_eq(name, name_len, "LEFT$") ||
             source_name_eq(name, name_len, "RIGHT$")) &&
            *after_name == '(') {
            int is_left = source_name_eq(name, name_len, "LEFT$");
            p = after_name + 1;
            uint8_t str_type = source_parse_expression(fe, cs, &p);
            if (str_type != T_STR) bc_set_error(cs, "String function requires a string argument");
            if (!source_expect_char(cs, &p, ',', "Expected ',' in string function")) return 0;
            uint8_t count_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, count_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after string function")) return 0;
            bc_emit_byte(cs, is_left ? OP_STR_LEFT : OP_STR_RIGHT);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "MID$") && *after_name == '(') {
            p = after_name + 1;
            uint8_t str_type = source_parse_expression(fe, cs, &p);
            if (str_type != T_STR) bc_set_error(cs, "MID$ requires a string argument");
            if (!source_expect_char(cs, &p, ',', "Expected ',' in MID$")) return 0;
            uint8_t start_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, start_type);
            source_skip_space(&p);
            if (*p == ',') {
                p++;
                uint8_t len_type = source_parse_expression(fe, cs, &p);
                source_emit_int_conversion(cs, len_type);
                if (!source_expect_char(cs, &p, ')', "Expected ')' after MID$")) return 0;
                bc_emit_byte(cs, OP_STR_MID3);
            } else {
                if (!source_expect_char(cs, &p, ')', "Expected ')' after MID$")) return 0;
                bc_emit_byte(cs, OP_STR_MID2);
            }
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "VAL") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type != T_STR) bc_set_error(cs, "VAL requires a string argument");
            if (!source_expect_char(cs, &p, ')', "Expected ')' after VAL")) return 0;
            bc_emit_byte(cs, OP_STR_VAL);
            *pp = p;
            return BC_T_NUM; /* an integer or a float, as the string reads */
        }

        if (source_name_eq(name, name_len, "STR$") && *after_name == '(' &&
            source_top_level_commas(after_name + 1) == 0) {
            /* The formatted forms, STR$(x, m[, n[, c$]]), are bridged. */
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression_n(fe, cs, &p);
            if (arg_type == T_STR) bc_set_error(cs, "STR$ requires a numeric argument");
            if (!source_expect_char(cs, &p, ')', "Expected ')' after STR$")) return 0;
            bc_emit_byte(cs, OP_STR_STR);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "INSTR") && *after_name == '(' &&
            source_top_level_commas(after_name + 1) < 3) {
            /* The four-argument (regular expression) form is bridged. */
            p = after_name + 1;
            uint8_t first_type = source_parse_expression(fe, cs, &p);
            if (!source_expect_char(cs, &p, ',', "Expected ',' in INSTR")) return 0;
            if (first_type == T_STR) {
                uint8_t needle_type = source_parse_expression(fe, cs, &p);
                if (needle_type != T_STR) bc_set_error(cs, "INSTR requires string arguments");
                if (!source_expect_char(cs, &p, ')', "Expected ')' after INSTR")) return 0;
                bc_emit_byte(cs, OP_STR_INSTR);
                bc_emit_byte(cs, 2);
            } else {
                source_emit_int_conversion(cs, first_type);
                uint8_t haystack_type = source_parse_expression(fe, cs, &p);
                if (haystack_type != T_STR) bc_set_error(cs, "INSTR requires string arguments");
                if (!source_expect_char(cs, &p, ',', "Expected ',' in INSTR")) return 0;
                uint8_t needle_type = source_parse_expression(fe, cs, &p);
                if (needle_type != T_STR) bc_set_error(cs, "INSTR requires string arguments");
                if (!source_expect_char(cs, &p, ')', "Expected ')' after INSTR")) return 0;
                bc_emit_byte(cs, OP_STR_INSTR);
                bc_emit_byte(cs, 3);
            }
            *pp = p;
            return T_INT;
        }

        if ((source_name_eq(name, name_len, "HEX$") ||
             source_name_eq(name, name_len, "OCT$") ||
             source_name_eq(name, name_len, "BIN$")) &&
            *after_name == '(' && source_top_level_commas(after_name + 1) == 0) {
            uint8_t op = source_name_eq(name, name_len, "HEX$") ? OP_STR_HEX : source_name_eq(name, name_len, "OCT$") ? OP_STR_OCT
                                                                                                                      : OP_STR_BIN;
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, arg_type);
            source_skip_space(&p);
            if (*p == ',') { /* the number of digits */
                p++;
                uint8_t width_type = source_parse_expression(fe, cs, &p);
                source_emit_int_conversion(cs, width_type);
            } else
                bc_emit_byte(cs, OP_PUSH_ZERO);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after numeric string function")) return 0;
            bc_emit_byte(cs, op);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "SPACE$") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, arg_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after SPACE$")) return 0;
            bc_emit_byte(cs, OP_STR_SPACE);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "STRING$") && *after_name == '(') {
            p = after_name + 1;
            uint8_t count_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, count_type);
            if (!source_expect_char(cs, &p, ',', "Expected ',' in STRING$")) return 0;
            uint8_t char_type = source_parse_expression(fe, cs, &p);
            if (char_type == T_STR)
                bc_emit_byte(cs, OP_STR_FILL_CHAR);
            else
                source_emit_int_conversion(cs, char_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after STRING$")) return 0;
            bc_emit_byte(cs, OP_STR_STRING);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "FIELD$") && *after_name == '(') {
            p = after_name + 1;
            uint8_t src_type = source_parse_expression(fe, cs, &p);
            if (src_type != T_STR) bc_set_error(cs, "FIELD$ requires a string source");
            if (!source_expect_char(cs, &p, ',', "Expected ',' in FIELD$")) return 0;
            uint8_t field_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, field_type);
            if (!source_expect_char(cs, &p, ',', "Expected ',' in FIELD$")) return 0;
            uint8_t delim_type = source_parse_expression(fe, cs, &p);
            if (delim_type != T_STR) bc_set_error(cs, "FIELD$ requires string delimiters");
            if (!source_expect_char(cs, &p, ')', "Expected ')' after FIELD$")) return 0;
            bc_emit_byte(cs, OP_STR_FIELD3);
            *pp = p;
            return T_STR;
        }

        if (source_name_eq(name, name_len, "RGB") && *after_name == '(') {
            p = after_name;
            uint8_t rgb_type = source_compile_rgb_call(fe, cs, &p);
            *pp = p;
            return rgb_type;
        }

        if (source_name_eq(name, name_len, "KEYDOWN") && *after_name == '(') {
            cs->shadow_impure++;
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, arg_type);
            source_skip_space(&p);
            if (*p != ')')
                bc_set_error(cs, "Expected ')' after KEYDOWN");
            else
                p++;
            source_emit_syscall_noaux(cs, BC_SYS_KEYDOWN, 1);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "PIN") && *after_name == '(') {
            cs->shadow_impure++;
            p = after_name + 1;
            source_compile_pin_operand(fe, cs, &p);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after PIN")) return 0;
            source_emit_syscall_noaux(cs, BC_SYS_PIN_READ, 1);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "PIXEL") && *after_name == '(') {
            p = after_name + 1;
            uint8_t x_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, x_type);
            if (!source_expect_char(cs, &p, ',', "Expected ',' after PIXEL x")) return 0;
            uint8_t y_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, y_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after PIXEL")) return 0;
            source_emit_syscall_noaux(cs, BC_SYS_GFX_PIXEL_READ, 2);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "MULSHR") && *after_name == '(' &&
            source_mulshr_is_builtin(cs, name, name_len)) {
            uint32_t a_start, a_end, b_start, b_end;
            p = after_name + 1;
            a_start = cs->code_len;
            uint8_t a_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, a_type);
            a_end = cs->code_len;
            if (!source_expect_char(cs, &p, ',', "Expected ',' after MULSHR a")) return 0;
            b_start = cs->code_len;
            uint8_t b_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, b_type);
            b_end = cs->code_len;
            if (!source_expect_char(cs, &p, ',', "Expected ',' after MULSHR b")) return 0;
            uint8_t bits_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, bits_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after MULSHR")) return 0;
            if (bc_opt_level >= 1 &&
                source_is_same_simple_int_load(cs, a_start, a_end, b_start, b_end)) {
                source_delete_bytes(cs, b_start, b_end - b_start);
                if (cs->has_error) return 0;
                bc_emit_byte(cs, OP_MATH_SQRSHR);
            } else
                bc_emit_byte(cs, OP_MATH_MULSHR);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "ASC") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type != T_STR) bc_set_error(cs, "ASC requires a string argument");
            source_skip_space(&p);
            if (*p != ')')
                bc_set_error(cs, "Expected ')' after ASC");
            else
                p++;
            bc_emit_byte(cs, OP_STR_ASC);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "CHR$") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, arg_type);
            source_skip_space(&p);
            if (*p != ')')
                bc_set_error(cs, "Expected ')' after CHR$");
            else
                p++;
            bc_emit_byte(cs, OP_STR_CHR);
            *pp = p;
            return T_STR;
        }

        if ((source_name_eq(name, name_len, "LCASE$") ||
             source_name_eq(name, name_len, "UCASE$")) &&
            *after_name == '(') {
            int is_lcase = source_name_eq(name, name_len, "LCASE$");
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type != T_STR) bc_set_error(cs, "Case conversion requires a string argument");
            source_skip_space(&p);
            if (*p != ')')
                bc_set_error(cs, "Expected ')' after string function");
            else
                p++;
            bc_emit_byte(cs, is_lcase ? OP_STR_LCASE : OP_STR_UCASE);
            *pp = p;
            return T_STR;
        }

        if ((source_name_eq(name, name_len, "SIN") ||
             source_name_eq(name, name_len, "COS") ||
             source_name_eq(name, name_len, "TAN") ||
             source_name_eq(name, name_len, "ATN") ||
             source_name_eq(name, name_len, "ASIN") ||
             source_name_eq(name, name_len, "ACOS") ||
             source_name_eq(name, name_len, "SQR") ||
             source_name_eq(name, name_len, "LOG") ||
             source_name_eq(name, name_len, "EXP") ||
             source_name_eq(name, name_len, "RAD") ||
             source_name_eq(name, name_len, "DEG")) &&
            *after_name == '(') {
            uint8_t op =
                source_name_eq(name, name_len, "SIN") ? OP_MATH_SIN : source_name_eq(name, name_len, "COS") ? OP_MATH_COS
                                                                  : source_name_eq(name, name_len, "TAN")   ? OP_MATH_TAN
                                                                  : source_name_eq(name, name_len, "ATN")   ? OP_MATH_ATN
                                                                  : source_name_eq(name, name_len, "ASIN")  ? OP_MATH_ASIN
                                                                  : source_name_eq(name, name_len, "ACOS")  ? OP_MATH_ACOS
                                                                  : source_name_eq(name, name_len, "SQR")   ? OP_MATH_SQR
                                                                  : source_name_eq(name, name_len, "LOG")   ? OP_MATH_LOG
                                                                  : source_name_eq(name, name_len, "EXP")   ? OP_MATH_EXP
                                                                  : source_name_eq(name, name_len, "RAD")   ? OP_MATH_RAD
                                                                                                            : OP_MATH_DEG;
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, arg_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after math function")) return 0;
            bc_emit_byte(cs, op);
            *pp = p;
            return T_NBR;
        }

        if (source_name_eq(name, name_len, "ATAN2") && *after_name == '(') {
            p = after_name + 1;
            uint8_t y_type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, y_type);
            if (!source_expect_char(cs, &p, ',', "Expected ',' in ATAN2")) return 0;
            uint8_t x_type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, x_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after ATAN2")) return 0;
            bc_emit_byte(cs, OP_MATH_ATAN2);
            *pp = p;
            return T_NBR;
        }

        if ((source_name_eq(name, name_len, "INT") ||
             source_name_eq(name, name_len, "ABS")) &&
            *after_name == '(') {
            int is_int = source_name_eq(name, name_len, "INT");
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type == T_STR) bc_set_error(cs, "Math function requires a numeric argument");
            if (is_int && arg_type == T_INT) bc_emit_byte(cs, OP_CVT_I2F);
            source_skip_space(&p);
            if (*p != ')')
                bc_set_error(cs, "Expected ')' after math function");
            else
                p++;
            bc_emit_byte(cs, is_int ? OP_MATH_INT : OP_MATH_ABS);
            *pp = p;
            return is_int ? T_INT : arg_type;
        }

        if ((source_name_eq(name, name_len, "FIX") ||
             source_name_eq(name, name_len, "CINT")) &&
            *after_name == '(') {
            int is_fix = source_name_eq(name, name_len, "FIX");
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, arg_type);
            if (!source_expect_char(cs, &p, ')', "Expected ')' after math function")) return 0;
            bc_emit_byte(cs, is_fix ? OP_MATH_FIX : OP_MATH_CINT);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "SGN") && *after_name == '(') {
            p = after_name + 1;
            uint8_t arg_type = source_parse_expression(fe, cs, &p);
            if (arg_type == T_STR) bc_set_error(cs, "SGN requires a numeric argument");
            if (!source_expect_char(cs, &p, ')', "Expected ')' after SGN")) return 0;
            bc_emit_byte(cs, OP_MATH_SGN);
            *pp = p;
            return T_INT;
        }

        if (source_name_eq(name, name_len, "CHOICE") && *after_name == '(') {
            /* Only the selected expression is evaluated, as in the
             * interpreter.  Any non-zero condition, 0.5 included, is true. */
            p = after_name + 1;
            uint8_t cond_type = source_parse_expression(fe, cs, &p);
            if (cond_type == T_NBR) {
                bc_emit_byte(cs, OP_PUSH_FLT);
                bc_emit_f64(cs, 0.0);
                source_emit_cmp_op(cs, OP_NE_F);
            } else if (cond_type != T_INT)
                bc_set_error(cs, "Expected a number");
            if (!source_expect_char(cs, &p, ',', "Syntax")) return 0;
            uint32_t to_else = source_emit_jmp_placeholder(cs, OP_JZ);
            uint8_t a_type = source_parse_expression(fe, cs, &p);
            if (!source_expect_char(cs, &p, ',', "Syntax")) return 0;
            uint32_t a_end = cs->code_len;
            uint32_t to_end = source_emit_jmp_placeholder(cs, OP_JMP);
            source_patch_jmp_here(cs, to_else);
            uint8_t b_type = source_parse_expression(fe, cs, &p);
            if (!source_expect_char(cs, &p, ')', "Syntax")) return 0;
            if (cs->has_error) {
                *pp = p;
                return 0;
            }
            uint8_t r_type = a_type;
            if (a_type != b_type) {
                if ((a_type | b_type) & T_STR) {
                    bc_set_error(cs, "Choice values must both be strings or both be numbers");
                    *pp = p;
                    return 0;
                }
                r_type = T_NBR;
                if (a_type == T_INT) {
                    /* Convert at the end of the first value: everything
                     * after it moves up one byte, so both jumps that cross
                     * the insertion point grow by one. */
                    source_insert_byte(cs, a_end, OP_CVT_I2F);
                    to_end++;
                    bc_patch_i16(cs, to_else, (int16_t)(a_end + 1 + 3 - (to_else + 2)));
                } else {
                    bc_emit_byte(cs, OP_CVT_I2F);
                }
            }
            source_patch_jmp_here(cs, to_end);
            *pp = p;
            return r_type;
        }

        if ((source_name_eq(name, name_len, "MIN") ||
             source_name_eq(name, name_len, "MAX")) &&
            *after_name == '(') {
            int is_min = source_name_eq(name, name_len, "MIN");
            p = after_name + 1;
            uint8_t arg1_type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, arg1_type);
            source_skip_space(&p);
            while (*p == ',') { /* one or more values, as the interpreter takes */
                p++;
                uint8_t argn_type = source_parse_expression(fe, cs, &p);
                source_emit_float_conversion(cs, argn_type);
                bc_emit_byte(cs, is_min ? OP_MATH_MIN : OP_MATH_MAX);
                if (cs->has_error) return 0;
                source_skip_space(&p);
            }
            if (!source_expect_char(cs, &p, ')', "Expected ')' after MIN/MAX")) return 0;
            *pp = p;
            return T_NBR;
        }

        int sf_name_len = (suffix_type != 0 && name_len > 0) ? name_len - 1 : name_len;
        int sf_idx = bc_find_subfun(cs, name, sf_name_len);
        if (sf_idx >= 0 && cs->subfuns[sf_idx].return_type != 0 &&
            !cs->subfuns[sf_idx].bridged && *after_name == '(') {
            /* a call names the FUNCTION as its definition does, suffix and all */
            if (suffix_type != cs->subfuns[sf_idx].suffix) {
                bc_set_error(cs, "Inconsistent type suffix");
                return 0;
            }
            p = after_name;
            int nargs = source_compile_call_args(fe, cs, &p, 1, sf_idx);
            if (cs->has_error) {
                *pp = p;
                return 0;
            }
            cs->shadow_impure++;
            bc_emit_byte(cs, OP_CALL_FUN);
            bc_emit_u16(cs, (uint16_t)sf_idx);
            bc_emit_byte(cs, (uint8_t)nargs);
            *pp = p;
            return cs->subfuns[sf_idx].return_type;
        }

        /* Check if this is a built-in interpreter function we should bridge.
         * Search tokentbl for T_FUN match (name with '(') and T_FNA match (name without). */
        {
            unsigned char tok_lookup[MAXVARLEN + 4];
            int tl_len = 0;
            int tok_idx = -1;
            uint8_t tok_flags = 0;

            /* Try T_FUN match: "NAME$(" — note `name` already includes
             * any `$`/`%`/`!` suffix (source_parse_varname keeps it). */
            if (*after_name == '(') {
                memcpy(tok_lookup, name, name_len);
                tl_len = name_len;
                tok_lookup[tl_len++] = '(';
                tok_lookup[tl_len] = 0;
                for (int ti = 0; ti < TokenTableSize - 1; ti++) {
                    if (str_equal(tok_lookup, tokentbl[ti].name)) {
                        tok_idx = ti;
                        tok_flags = tokentbl[ti].type;
                        break;
                    }
                }
            }

            /* Try T_FNA match: "NAME$" (no-argument function) */
            if (tok_idx < 0) {
                memcpy(tok_lookup, name, name_len);
                tl_len = name_len;
                tok_lookup[tl_len] = 0;
                for (int ti = 0; ti < TokenTableSize - 1; ti++) {
                    if ((tokentbl[ti].type & T_FNA) &&
                        str_equal(tok_lookup, tokentbl[ti].name)) {
                        tok_idx = ti;
                        tok_flags = tokentbl[ti].type;
                        break;
                    }
                }
            }

            if (tok_idx >= 0) {
                /* Determine return type and bridge opcode */
                uint8_t ret_type;
                uint8_t bridge_op;
                uint8_t dyn_type = 0;
                if ((tok_flags & T_FUN) && *after_name == '(')
                    dyn_type = source_bridge_result_type(cs, name, name_len, name_src,
                                                         after_name + 1, tok_flags);
                if (dyn_type == T_STR) {
                    ret_type = T_STR;
                    bridge_op = OP_BRIDGE_FUN_S;
                } else if (dyn_type == T_INT) {
                    ret_type = T_INT;
                    bridge_op = OP_BRIDGE_FUN_I;
                } else if (dyn_type == T_NBR) {
                    ret_type = T_NBR;
                    bridge_op = OP_BRIDGE_FUN_F;
                } else if (source_ctrlval_numeric_hint && source_name_eq(name, name_len, "CTRLVAL")) {
                    ret_type = T_NBR;
                    bridge_op = OP_BRIDGE_FUN_F;
                } else if (tok_flags & T_STR) {
                    ret_type = T_STR;
                    bridge_op = OP_BRIDGE_FUN_S;
                } else if (tok_flags & T_INT) {
                    ret_type = T_INT;
                    bridge_op = OP_BRIDGE_FUN_I;
                } else {
                    ret_type = T_NBR;
                    bridge_op = OP_BRIDGE_FUN_F;
                }

                if (tok_flags & T_FUN) {
                    /* Function with arguments: scan to matching ')' in source */
                    const char * paren = after_name; /* points to '(' */
                    int depth = 1;
                    const char * scan = paren + 1;
                    while (*scan && depth > 0) {
                        if (*scan == '(')
                            depth++;
                        else if (*scan == ')')
                            depth--;
                        scan++;
                    }
                    if (depth != 0) {
                        bc_set_error(cs, "Unmatched parenthesis in bridged function");
                        *pp = p;
                        return 0;
                    }

                    source_emit_bridge_fun_args(cs, bridge_op, tok_idx, paren, scan);
                    p = scan; /* advance past closing ')' */
                } else {
                    /* T_FNA: no arguments */
                    source_bridge_because_fun(tok_idx);
                    bc_note_bridge_site(cs);
                    bc_emit_byte(cs, bridge_op);
                    bc_emit_u16(cs, (uint16_t)tok_idx);
                    bc_emit_u16(cs, 0);
                    /* p stays where it was — no args to consume */
                }

                *pp = p;
                return ret_type;
            }
        }

        if (*after_name == '(') {
            p = after_name;
            int ndim = source_parse_array_indices(fe, cs, &p);
            if (cs->has_error) {
                *pp = p;
                return 0;
            }
            int is_local = 0;
            uint16_t slot = source_resolve_var(cs, name, name_len, type, 1, &is_local);
            if (!is_local && slot != 0xFFFF) bc_slot_make_array(cs, slot);

            /* Struct array element field access — `points(i).x` up through
             * `points(i).b(j).c(k)` — the chain walker resolves each `.name`
             * and emits inner index expressions, then emits FIELD / ELEM /
             * NESTED based on chain shape.  Outer indices are already on the
             * stack from source_parse_array_indices above. */
            if (!is_local && slot != 0xFFFF && cs->slots[slot].type == T_STRUCT) {
                const char * after_idx = p;
                source_skip_space(&after_idx);
                if (*after_idx == '.') {
                    uint8_t t = source_emit_struct_chain_load(fe, cs, slot, ndim,
                                                              NULL, 0, &after_idx);
                    if (cs->has_error) {
                        *pp = after_idx;
                        return 0;
                    }
                    *pp = after_idx;
                    return t;
                }
                /* Whole-element read (Phase 5) — not supported yet. */
                bc_set_error(cs, "Whole-struct element read not yet supported");
                *pp = p;
                return 0;
            }

            source_emit_load_array(cs, slot, type, is_local, ndim);
            *pp = p;
            return type;
        }

        int is_local = 0;
        uint16_t slot = source_resolve_var(cs, name, name_len, type, 1, &is_local);
        if (slot == 0xFFFF) {
            *pp = p;
            return 0;
        }
        /* Inline known constants — emit literal instead of slot load */
        if (!is_local && slot < cs->slot_count && cs->slots[slot].is_const) {
            if (cs->slots[slot].type & T_INT) {
                bc_emit_byte(cs, OP_PUSH_INT);
                bc_emit_i64(cs, cs->slots[slot].const_ival);
                *pp = p;
                return T_INT;
            } else if (cs->slots[slot].type & T_NBR) {
                bc_emit_byte(cs, OP_PUSH_FLT);
                bc_emit_f64(cs, cs->slots[slot].const_fval);
                *pp = p;
                return T_NBR;
            }
        }
        bc_emit_load_var(cs, slot, type, is_local);
        *pp = p;
        return type;
    }

    bc_set_error(cs, "Unsupported expression near: %.24s", p);
    *pp = p;
    return 0;
}

/* The kinds:8 operand of OP_POW_N / OP_ARITH_N / OP_CMP_N. */
static uint8_t source_num_kind(uint8_t type) {
    return type == BC_T_NUM ? BC_KIND_TAG : type == T_INT ? BC_KIND_INT
                                                          : BC_KIND_FLT;
}

static uint8_t source_num_kinds(uint8_t left, uint8_t right) {
    return (uint8_t)(source_num_kind(left) | (source_num_kind(right) << 2));
}

static uint8_t source_parse_unary(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (source_keyword(&p, "NOT")) {
        *pp = p;
        uint8_t type = source_parse_unary(fe, cs, pp);
        source_emit_int_conversion(cs, type);
        bc_emit_byte(cs, OP_NOT);
        return T_INT;
    }
    if (source_keyword(&p, "INV")) {
        *pp = p;
        uint8_t type = source_parse_unary(fe, cs, pp);
        source_emit_int_conversion(cs, type);
        bc_emit_byte(cs, OP_INV);
        return T_INT;
    }
    if (*p == '+') {
        p++;
        *pp = p;
        return source_parse_unary(fe, cs, pp);
    }
    if (*p == '-') {
        p++;
        *pp = p;
        uint8_t type = source_parse_unary(fe, cs, pp);
        if (cs->has_error) return 0;
        if (type == T_INT)
            bc_emit_byte(cs, OP_NEG_I);
        else if (type == T_NBR)
            bc_emit_byte(cs, OP_NEG_F);
        else if (type == BC_T_NUM)
            bc_emit_byte(cs, OP_NEG_N);
        else
            bc_set_error(cs, "Unary '-' requires a numeric expression");
        return type;
    }
    return source_parse_primary(fe, cs, pp);
}

static uint8_t source_parse_power_expr(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint8_t left = source_parse_unary(fe, cs, pp);
    if (cs->has_error) return 0;

    while (1) {
        const char * p = *pp;
        source_skip_space(&p);
        if (*p != '^') break;
        p++;

        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_unary(fe, cs, &p);
        if (cs->has_error) return 0;
        /* integer ^ integer is an integer when the exponent is >= 0 and a
         * float when it is negative, as in the interpreter.  A constant
         * exponent settles it here; otherwise it is settled at run time. */
        int const_exp = 0;
        int64_t e = 0;
        if (left == T_INT && right == T_INT && cs->code_len == right_start + 9 &&
            cs->code[right_start] == OP_PUSH_INT) {
            memcpy(&e, &cs->code[right_start + 1], sizeof(e));
            const_exp = 1;
            if (e >= 0) {
                bc_emit_byte(cs, OP_POW_I);
                *pp = p;
                continue;
            }
        }
        if (!const_exp && !(left & T_STR) && !(right & T_STR) && left && right &&
            (left == BC_T_NUM || right == BC_T_NUM || (left == T_INT && right == T_INT))) {
            bc_emit_byte(cs, OP_POW_N);
            bc_emit_byte(cs, source_num_kinds(left, right));
            left = (left == T_NBR || right == T_NBR) ? T_NBR : BC_T_NUM;
            *pp = p;
            continue;
        }
        if (left == T_INT)
            source_insert_byte(cs, right_start, OP_CVT_I2F);
        else if (left != T_NBR)
            bc_set_error(cs, "Power requires numeric expressions");
        if (right == T_INT)
            bc_emit_byte(cs, OP_CVT_I2F);
        else if (right != T_NBR)
            bc_set_error(cs, "Power requires numeric expressions");
        bc_emit_byte(cs, OP_POW_F);
        left = T_NBR;
        *pp = p;
    }

    return left;
}

static uint8_t source_emit_numeric_binary(BCCompiler * cs, uint8_t left, uint8_t right,
                                          uint32_t right_start, char op) {
    if ((left & T_STR) || (right & T_STR)) {
        if (op == '+' && (left & T_STR) && (right & T_STR)) {
            bc_emit_byte(cs, OP_ADD_S);
            return T_STR;
        }
        bc_set_error(cs, "Invalid string operator");
        return 0;
    }

    if (op == '/') {
        if (left == T_INT) source_insert_byte(cs, right_start, OP_CVT_I2F);
        if (left == BC_T_NUM) source_insert_byte(cs, right_start, OP_TO_F);
        source_emit_float_conversion(cs, right);
        bc_emit_byte(cs, OP_DIV_F);
        return T_NBR;
    }

    if (op == '\\' || op == 'm') {
        if (left == T_NBR) source_insert_byte(cs, right_start, OP_CVT_F2I);
        if (left == BC_T_NUM) source_insert_byte(cs, right_start, OP_TO_I);
        source_emit_int_conversion(cs, right);
        bc_emit_byte(cs, op == 'm' ? OP_MOD_I : OP_IDIV_I);
        return T_INT;
    }

    if (left == BC_T_NUM || right == BC_T_NUM) {
        if (op != '+' && op != '-' && op != '*') {
            bc_set_error(cs, "Unsupported numeric operator");
            return 0;
        }
        bc_emit_byte(cs, OP_ARITH_N);
        bc_emit_byte(cs, (uint8_t)op);
        bc_emit_byte(cs, source_num_kinds(left, right));
        return (left == T_NBR || right == T_NBR) ? T_NBR : BC_T_NUM;
    }

    if (left == T_NBR || right == T_NBR) {
        if (left == T_INT) source_insert_byte(cs, right_start, OP_CVT_I2F);
        if (right == T_INT) bc_emit_byte(cs, OP_CVT_I2F);
        switch (op) {
        case '+':
            bc_emit_byte(cs, OP_ADD_F);
            break;
        case '-':
            bc_emit_byte(cs, OP_SUB_F);
            break;
        case '*':
            bc_emit_byte(cs, OP_MUL_F);
            break;
        default:
            bc_set_error(cs, "Unsupported numeric operator");
            return 0;
        }
        return T_NBR;
    }

    switch (op) {
    case '+':
        bc_emit_byte(cs, OP_ADD_I);
        break;
    case '-':
        bc_emit_byte(cs, OP_SUB_I);
        break;
    case '*':
        bc_emit_byte(cs, OP_MUL_I);
        break;
    default:
        bc_set_error(cs, "Unsupported numeric operator");
        return 0;
    }
    return T_INT;
}

static int source_match_compare(const char ** pp, char * op) {
    const char * p = *pp;
    source_skip_space(&p);
    if (p[0] == '<' && p[1] == '>') {
        *op = 'n';
        *pp = p + 2;
        return 1;
    }
    if (p[0] == '<' && p[1] == '=') {
        *op = 'l';
        *pp = p + 2;
        return 1;
    }
    if (p[0] == '>' && p[1] == '=') {
        *op = 'g';
        *pp = p + 2;
        return 1;
    }
    /* MMBasic accepts the reversed spellings =< and => as <= and >=. */
    if (p[0] == '=' && p[1] == '<') {
        *op = 'l';
        *pp = p + 2;
        return 1;
    }
    if (p[0] == '=' && p[1] == '>') {
        *op = 'g';
        *pp = p + 2;
        return 1;
    }
    if (*p == '=') {
        *op = '=';
        *pp = p + 1;
        return 1;
    }
    if (*p == '<') {
        *op = '<';
        *pp = p + 1;
        return 1;
    }
    if (*p == '>') {
        *op = '>';
        *pp = p + 1;
        return 1;
    }
    return 0;
}

static uint8_t source_emit_compare(BCCompiler * cs, uint8_t left, uint8_t right,
                                   uint32_t right_start, char op) {
    if ((left & T_STR) || (right & T_STR)) {
        if (!(left & T_STR) || !(right & T_STR)) {
            bc_set_error(cs, "Cannot compare string with numeric expression");
            return 0;
        }
        switch (op) {
        case '=':
            bc_emit_byte(cs, OP_EQ_S);
            break;
        case 'n':
            bc_emit_byte(cs, OP_NE_S);
            break;
        case '<':
            bc_emit_byte(cs, OP_LT_S);
            break;
        case '>':
            bc_emit_byte(cs, OP_GT_S);
            break;
        case 'l':
            bc_emit_byte(cs, OP_LE_S);
            break;
        case 'g':
            bc_emit_byte(cs, OP_GE_S);
            break;
        default:
            bc_set_error(cs, "Unsupported comparison");
            return 0;
        }
        return T_INT;
    }

    if (left == BC_T_NUM || right == BC_T_NUM) {
        bc_emit_byte(cs, OP_CMP_N);
        bc_emit_byte(cs, (uint8_t)op);
        bc_emit_byte(cs, source_num_kinds(left, right));
        return T_INT;
    }

    if (left == T_NBR || right == T_NBR) {
        if (left == T_INT) source_insert_byte(cs, right_start, OP_CVT_I2F);
        if (right == T_INT) bc_emit_byte(cs, OP_CVT_I2F);
        switch (op) {
        case '=':
            source_emit_cmp_op(cs, OP_EQ_F);
            break;
        case 'n':
            source_emit_cmp_op(cs, OP_NE_F);
            break;
        case '<':
            source_emit_cmp_op(cs, OP_LT_F);
            break;
        case '>':
            source_emit_cmp_op(cs, OP_GT_F);
            break;
        case 'l':
            source_emit_cmp_op(cs, OP_LE_F);
            break;
        case 'g':
            source_emit_cmp_op(cs, OP_GE_F);
            break;
        default:
            bc_set_error(cs, "Unsupported comparison");
            return 0;
        }
        return T_INT;
    }

    switch (op) {
    case '=':
        source_emit_cmp_op(cs, OP_EQ_I);
        break;
    case 'n':
        source_emit_cmp_op(cs, OP_NE_I);
        break;
    case '<':
        source_emit_cmp_op(cs, OP_LT_I);
        break;
    case '>':
        source_emit_cmp_op(cs, OP_GT_I);
        break;
    case 'l':
        source_emit_cmp_op(cs, OP_LE_I);
        break;
    case 'g':
        source_emit_cmp_op(cs, OP_GE_I);
        break;
    default:
        bc_set_error(cs, "Unsupported comparison");
        return 0;
    }
    return T_INT;
}

static uint8_t source_emit_int_binary(BCCompiler * cs, uint8_t left, uint8_t right,
                                      uint32_t right_start, uint8_t op) {
    if (left == T_NBR)
        source_insert_byte(cs, right_start, OP_CVT_F2I);
    else if (left == BC_T_NUM)
        source_insert_byte(cs, right_start, OP_TO_I);
    else if (left != T_INT)
        bc_set_error(cs, "Expected numeric expression");
    source_emit_int_conversion(cs, right);
    bc_emit_byte(cs, op);
    return T_INT;
}

static uint8_t source_parse_mul_expr(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint32_t expr_start = cs->code_len;
    uint8_t left = source_parse_power_expr(fe, cs, pp);
    if (cs->has_error) return 0;

    while (1) {
        const char * p = *pp;
        source_skip_space(&p);
        char op = 0;
        if (*p == '*' || *p == '/' || *p == '\\') {
            op = *p++;
        } else {
            const char * q = p;
            if (source_keyword(&q, "MOD")) {
                op = 'm';
                p = q;
            } else {
                break;
            }
        }
        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_power_expr(fe, cs, &p);
        if (cs->has_error) return 0;
        if (op == '\\' && source_try_fuse_mulshr(cs, left, right, expr_start, right_start)) {
            left = T_INT;
            *pp = p;
            continue;
        }
        left = source_emit_numeric_binary(cs, left, right, right_start, op);
        *pp = p;
    }

    return left;
}

static uint8_t source_parse_add_expr(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint8_t left = source_parse_mul_expr(fe, cs, pp);
    if (cs->has_error) return 0;

    while (1) {
        const char * p = *pp;
        source_skip_space(&p);
        if (*p != '+' && *p != '-') break;
        char op = *p++;
        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_mul_expr(fe, cs, &p);
        if (cs->has_error) return 0;
        if (source_try_fuse_mulshradd(cs, left, right, right_start, op)) {
            left = T_INT;
            *pp = p;
            continue;
        }
        left = source_emit_numeric_binary(cs, left, right, right_start, op);
        *pp = p;
    }

    return left;
}

static uint8_t source_parse_shift_expr(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint8_t left = source_parse_add_expr(fe, cs, pp);
    if (cs->has_error) return 0;

    while (1) {
        const char * p = *pp;
        source_skip_space(&p);
        uint8_t op = 0;
        if (p[0] == '<' && p[1] == '<') {
            op = OP_SHL;
            p += 2;
        } else if (p[0] == '>' && p[1] == '>') {
            op = OP_SHR;
            p += 2;
        } else {
            break;
        }
        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_add_expr(fe, cs, &p);
        if (cs->has_error) return 0;
        left = source_emit_int_binary(cs, left, right, right_start, op);
        *pp = p;
    }

    return left;
}

static uint8_t source_parse_expression_n(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint8_t left = source_parse_shift_expr(fe, cs, pp);
    if (cs->has_error) return 0;

    const char * p = *pp;
    char op = 0;
    if (source_match_compare(&p, &op)) {
        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_shift_expr(fe, cs, &p);
        if (cs->has_error) return 0;
        left = source_emit_compare(cs, left, right, right_start, op);
        *pp = p;
    }

    while (1) {
        p = *pp;
        source_skip_space(&p);
        uint8_t bool_op = 0;
        const char * q = p;
        if (source_keyword(&q, "AND")) {
            bool_op = OP_AND;
            p = q;
        } else if (source_keyword(&q, "OR")) {
            bool_op = OP_OR;
            p = q;
        } else if (source_keyword(&q, "XOR")) {
            bool_op = OP_XOR;
            p = q;
        } else {
            break;
        }

        uint32_t right_start = cs->code_len;
        uint8_t right = source_parse_shift_expr(fe, cs, &p);
        if (cs->has_error) return 0;

        char cmp_op = 0;
        if (source_match_compare(&p, &cmp_op)) {
            uint32_t cmp_right_start = cs->code_len;
            uint8_t cmp_right = source_parse_shift_expr(fe, cs, &p);
            if (cs->has_error) return 0;
            right = source_emit_compare(cs, right, cmp_right, cmp_right_start, cmp_op);
        }

        left = source_emit_int_binary(cs, left, right, right_start, bool_op);
        *pp = p;
    }

    return left;
}

static uint8_t source_parse_expression(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    uint8_t type = source_parse_expression_n(fe, cs, pp);
    if (type == BC_T_NUM) {
        bc_emit_byte(cs, OP_TO_F);
        type = T_NBR;
    }
    return type;
}

static uint8_t source_parse_rhs(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                uint8_t vtype) {
    const char * saved_start = source_rhs_start;
    uint8_t saved_type = source_rhs_type;
    const char * q = *pp;
    source_skip_space(&q);
    source_rhs_start = q;
    source_rhs_type = (vtype & T_STR) ? T_STR : (vtype & T_INT) ? T_INT
                                                                : T_NBR;
    const uint8_t want = source_rhs_type;
    SourceShadowMark shadow;
    source_shadow_mark(cs, q, &shadow);
    uint8_t etype = source_parse_expression_n(fe, cs, pp);
    source_rhs_start = saved_start;
    source_rhs_type = saved_type;
    if (etype == BC_T_NUM) {
        /* the run-time type meets the target's: an integer target keeps
         * every bit of an integer result */
        if (vtype & T_INT) {
            bc_emit_byte(cs, OP_TO_I);
            etype = T_INT;
        } else {
            bc_emit_byte(cs, OP_TO_F);
            etype = T_NBR;
        }
    }
    return source_shadow_value(fe, cs, &shadow, *pp, etype, want);
}

static void source_compile_assignment(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;

    // Phase 5: whole-struct assignments (scalar struct / struct array element /
    // struct-member chain ending at a T_STRUCT node) don't have native opcodes;
    // we bridge the whole statement to the interpreter's cmd_let.  This also
    // handles the RHS regardless of shape (scalar, array-elem, nested member,
    // function return) because the interpreter resolves it via findvar.
    if (source_lhs_is_whole_struct(cs, p)) {
        /* Advance pp past the statement so the caller's statement_end is OK,
         * but emit the original raw text as a BRIDGE_CMD. */
        const char * line_end = p;
        while (*line_end && *line_end != ':' && *line_end != '\'') line_end++;
        size_t len = (size_t)(line_end - p);
        if (len >= STRINGSIZE) len = STRINGSIZE - 1;
        char tmp[STRINGSIZE];
        memcpy(tmp, p, len);
        tmp[len] = 0;
        source_emit_bridge_for_stmt(cs, tmp);
        *pp = line_end;
        return;
    }

    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t vtype = 0;
    if (!source_parse_varname(&p, name, &name_len, &vtype)) {
        bc_set_error(cs, "Expected variable");
        *pp = p;
        return;
    }

    if (source_name_eq(name, name_len, "PIN")) {
        uint8_t type;
        source_skip_space(&p);
        if (*p != '(') {
            bc_set_error(cs, "Expected '(' after PIN");
            *pp = p;
            return;
        }
        p++;
        source_compile_pin_operand(fe, cs, &p);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        if (!source_expect_char(cs, &p, ')', "Expected ')' after PIN")) {
            *pp = p;
            return;
        }
        source_skip_space(&p);
        if (*p != '=') {
            bc_set_error(cs, "Expected '='");
            *pp = p;
            return;
        }
        p++;
        type = source_parse_expression(fe, cs, &p);
        source_emit_int_conversion(cs, type);
        bc_emit_byte(cs, OP_PIN_WRITE);
        *pp = p;
        return;
    }

    if (vtype == 0) vtype = source_default_var_type(cs, name, name_len);

    // Struct-member store: pt.x = expr / a.b.c = expr / a.b(j).c = expr.
    // Fallthrough behaviour matches the read side — non-struct names take the
    // normal path and legacy dotted names are unaffected.
    source_skip_space(&p);
    if (memchr(name, '.', name_len)) {
        uint16_t tmp_slot = 0;
        int leaf_type = 0, leaf_size = 0, scalar_off = 0, final_off = 0, nseg = 0;
        int nested_off[CHAIN_MAX_NESTED];
        int nested_stride[CHAIN_MAX_NESTED];
        int r = source_try_begin_struct_field_store(fe, cs, name, name_len, &p,
                                                    &tmp_slot, &leaf_type, &leaf_size,
                                                    &scalar_off, &final_off, &nseg,
                                                    nested_off, nested_stride);
        if (r == 2) {
            // Walker already emitted any nested-index exprs; RHS goes next.
            source_skip_space(&p);
            if (*p != '=') {
                bc_set_error(cs, "Expected '='");
                *pp = p;
                return;
            }
            p++;
            SourceShadowMark shadow;
            source_shadow_mark(cs, p, &shadow);
            uint8_t etype = source_parse_expression(fe, cs, &p);
            if (cs->has_error) {
                *pp = p;
                return;
            }
            if (leaf_type == T_STR || leaf_type == T_INT || leaf_type == T_NBR)
                etype = source_shadow_value(fe, cs, &shadow, p, etype, (uint8_t)leaf_type);
            if ((leaf_type == T_STR) && !(etype & T_STR)) {
                bc_set_error(cs, "Cannot assign numeric expression to string member");
                *pp = p;
                return;
            }
            if ((leaf_type != T_STR) && (etype & T_STR)) {
                bc_set_error(cs, "Cannot assign string expression to numeric member");
                *pp = p;
                return;
            }
            if ((leaf_type == T_INT) && (etype & T_NBR))
                bc_emit_byte(cs, OP_CVT_F2I);
            else if ((leaf_type == T_NBR) && (etype & T_INT))
                bc_emit_byte(cs, OP_CVT_I2F);
            source_emit_struct_chain_store_finish(cs, tmp_slot, /*outer_ndim=*/0,
                                                  leaf_type, leaf_size,
                                                  scalar_off, final_off,
                                                  nseg, nested_off, nested_stride);
            *pp = p;
            return;
        }
        if (r == 1) {
            *pp = p;
            return;
        } // error already reported
    }

    int is_local = 0;
    uint16_t slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);
    source_skip_space(&p);
    if (*p == '(') {
        int ndim = source_parse_array_indices(fe, cs, &p);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        if (!is_local && slot != 0xFFFF) bc_slot_make_array(cs, slot);
        source_skip_space(&p);

        /* Struct array element field store — `points(i).x = ...` through
         * `points(i).b(j).c = ...`.  The chain walker emits nested-index
         * expressions while it walks; we then parse the RHS (also pushed) and
         * call the finish helper to emit the right opcode. */
        if (!is_local && slot != 0xFFFF && cs->slots[slot].type == T_STRUCT && *p == '.') {
            int sidx = cs->slots[slot].struct_idx;
            if (sidx < 0 || sidx >= g_structcnt || g_structtbl[sidx] == NULL) {
                bc_set_error(cs, "Invalid struct type on slot");
                *pp = p;
                return;
            }
            int leaf_type = 0, leaf_size = 0, scalar_off = 0, final_off = 0, nseg = 0;
            int nested_off[CHAIN_MAX_NESTED];
            int nested_stride[CHAIN_MAX_NESTED];
            if (!source_emit_struct_chain_store(fe, cs, slot, ndim,
                                                NULL, 0, &p,
                                                &leaf_type, &leaf_size,
                                                &scalar_off, &final_off, &nseg,
                                                nested_off, nested_stride)) {
                *pp = p;
                return;
            }
            source_skip_space(&p);
            if (*p != '=') {
                bc_set_error(cs, "Expected '='");
                *pp = p;
                return;
            }
            p++;
            SourceShadowMark shadow;
            source_shadow_mark(cs, p, &shadow);
            uint8_t etype = source_parse_expression(fe, cs, &p);
            if (cs->has_error) {
                *pp = p;
                return;
            }
            if (leaf_type == T_STR || leaf_type == T_INT || leaf_type == T_NBR)
                etype = source_shadow_value(fe, cs, &shadow, p, etype, (uint8_t)leaf_type);
            if ((leaf_type == T_STR) && !(etype & T_STR)) {
                bc_set_error(cs, "Cannot assign numeric expression to string member");
                *pp = p;
                return;
            }
            if ((leaf_type != T_STR) && (etype & T_STR)) {
                bc_set_error(cs, "Cannot assign string expression to numeric member");
                *pp = p;
                return;
            }
            if ((leaf_type == T_INT) && (etype & T_NBR))
                bc_emit_byte(cs, OP_CVT_F2I);
            else if ((leaf_type == T_NBR) && (etype & T_INT))
                bc_emit_byte(cs, OP_CVT_I2F);
            source_emit_struct_chain_store_finish(cs, slot, ndim,
                                                  leaf_type, leaf_size,
                                                  scalar_off, final_off,
                                                  nseg, nested_off, nested_stride);
            *pp = p;
            return;
        }

        if (*p != '=') {
            bc_set_error(cs, "Expected '='");
            *pp = p;
            return;
        }
        p++;

        uint8_t etype = source_parse_rhs(fe, cs, &p, vtype);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        if ((vtype & T_STR) && !(etype & T_STR)) {
            bc_set_error(cs, "Cannot assign numeric expression to string array");
            *pp = p;
            return;
        }
        if (!(vtype & T_STR) && (etype & T_STR)) {
            bc_set_error(cs, "Cannot assign string expression to numeric array");
            *pp = p;
            return;
        }
        if ((vtype & T_INT) && (etype & T_NBR))
            bc_emit_byte(cs, OP_CVT_F2I);
        else if ((vtype & T_NBR) && (etype & T_INT))
            bc_emit_byte(cs, OP_CVT_I2F);
        source_emit_store_array(cs, slot, vtype, is_local, ndim);
        *pp = p;
        return;
    }

    if (*p != '=') {
        bc_set_error(cs, "Expected '='");
        *pp = p;
        return;
    }
    p++;

    uint32_t expr_start = cs->code_len;
    uint8_t etype = source_parse_rhs(fe, cs, &p, vtype);
    if (cs->has_error) {
        *pp = p;
        return;
    }

    if ((vtype & T_STR) && !(etype & T_STR)) {
        bc_set_error(cs, "Cannot assign numeric expression to string variable");
        *pp = p;
        return;
    }
    if (!(vtype & T_STR) && (etype & T_STR)) {
        bc_set_error(cs, "Cannot assign string expression to numeric variable");
        *pp = p;
        return;
    }
    if (source_try_fuse_mov_assignment(cs, expr_start, slot, is_local, vtype, etype)) {
        *pp = p;
        return;
    }
    source_emit_store_converted(cs, slot, vtype, etype, is_local);

    *pp = p;
}

static void source_compile_for(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t vtype = 0;
    if (!source_parse_varname(&p, name, &name_len, &vtype)) {
        bc_set_error(cs, "Expected variable after FOR");
        *pp = p;
        return;
    }
    if (vtype == 0) {
        vtype = source_default_var_type(cs, name, name_len);
    }

    int is_local = 0;
    source_skip_space(&p);
    if (*p != '=') {
        bc_set_error(cs, "Expected '=' in FOR");
        *pp = p;
        return;
    }
    p++;

    uint16_t var_slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);
    const uint8_t want = vtype == T_INT ? T_INT : T_NBR;
    SourceShadowMark shadow;
    source_shadow_mark(cs, p, &shadow);
    uint8_t start_type = source_parse_expression_bridged(fe, cs, &p, source_find_keyword_outside_string(p, "TO"), want);
    if (cs->has_error) {
        *pp = p;
        return;
    }
    start_type = source_shadow_value(fe, cs, &shadow, p, start_type, want);
    source_emit_store_converted(cs, var_slot, vtype, start_type, is_local);

    source_skip_space(&p);
    if (!source_keyword(&p, "TO")) {
        bc_set_error(cs, "Expected TO in FOR");
        *pp = p;
        return;
    }

    int lim_is_local = (cs->current_subfun >= 0);
    uint16_t lim_slot, step_slot;
    if (lim_is_local) {
        lim_slot = source_alloc_hidden_local(cs, vtype);
        step_slot = source_alloc_hidden_local(cs, vtype);
    } else {
        lim_slot = source_alloc_hidden_slot(cs, vtype);
        step_slot = source_alloc_hidden_slot(cs, vtype);
    }

    source_shadow_mark(cs, p, &shadow);
    uint8_t limit_type = source_parse_expression_bridged(fe, cs, &p, source_find_keyword_outside_string(p, "STEP"), want);
    if (cs->has_error) {
        *pp = p;
        return;
    }
    limit_type = source_shadow_value(fe, cs, &shadow, p, limit_type, want);
    source_emit_store_converted(cs, lim_slot, vtype, limit_type, lim_is_local);

    source_skip_space(&p);
    if (source_keyword(&p, "STEP")) {
        source_shadow_mark(cs, p, &shadow);
        uint8_t step_type = source_parse_expression_bridged(fe, cs, &p, NULL, want);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        step_type = source_shadow_value(fe, cs, &shadow, p, step_type, want);
        source_emit_store_converted(cs, step_slot, vtype, step_type, lim_is_local);
    } else {
        if (vtype == T_INT)
            bc_emit_byte(cs, OP_PUSH_ONE);
        else {
            bc_emit_byte(cs, OP_PUSH_FLT);
            bc_emit_f64(cs, 1.0);
        }
        bc_emit_store_var(cs, step_slot, vtype, lim_is_local);
    }

    uint16_t enc_var = var_slot | (is_local ? 0x8000 : 0);
    uint16_t enc_lim = lim_slot | (lim_is_local ? 0x8000 : 0);
    uint16_t enc_step = step_slot | (lim_is_local ? 0x8000 : 0);

    bc_emit_byte(cs, (vtype == T_INT) ? OP_FOR_INIT_I : OP_FOR_INIT_F);
    bc_emit_u16(cs, enc_var);
    bc_emit_u16(cs, enc_lim);
    bc_emit_u16(cs, enc_step);
    uint32_t exit_patch = cs->code_len;
    bc_emit_i16(cs, 0);

    uint32_t loop_top = cs->code_len;
    bc_nest_push(cs, NEST_FOR);
    BCNestEntry * ne = bc_nest_top(cs);
    if (ne) {
        ne->addr1 = loop_top;
        ne->addr2 = exit_patch;
        ne->var_slot = enc_var;
        ne->lim_slot = enc_lim;
        ne->step_slot = enc_step;
        ne->var_type = vtype;
    }

    *pp = p;
}

/* Emit the loop-back / exit code that closes the innermost open FOR loop. */
static void source_emit_for_next_close(BCCompiler * cs, BCNestEntry * ne) {
    /* CONTINUE FOR jumps here, to the increment/test at the NEXT. */
    for (int i = 0; i < ne->continue_fixup_count; i++)
        source_patch_jmp_here(cs, ne->continue_fixups[i]);

    bc_emit_byte(cs, (ne->var_type == T_INT) ? OP_FOR_NEXT_I : OP_FOR_NEXT_F);
    bc_emit_u16(cs, ne->var_slot);
    bc_emit_u16(cs, ne->lim_slot);
    bc_emit_u16(cs, ne->step_slot);
    bc_emit_i16(cs, (int16_t)(ne->addr1 - (cs->code_len + 2)));

    bc_patch_i16(cs, ne->addr2, (int16_t)(cs->code_len - (ne->addr2 + 2)));
    for (int i = 0; i < ne->exit_fixup_count; i++)
        source_patch_jmp_here(cs, ne->exit_fixups[i]);
    bc_nest_pop(cs);
}

static void source_compile_next(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    if (fe->fast_next_loop) {
        fe->fast_next_loop = 0;
        bc_set_error(cs, "'!FAST not yet supported for FOR loops (use DO WHILE instead)");
        return;
    }
    BCNestEntry * ne = bc_nest_find(cs, NEST_FOR);
    if (!ne) {
        bc_set_error(cs, "NEXT without matching FOR");
        return;
    }
    source_emit_for_next_close(cs, ne);

    /* `NEXT v1, v2, ...` closes one nested FOR per listed variable, innermost
     * first. The variable names themselves are advisory and not checked. */
    const char * p = *pp;
    source_skip_space(&p);
    if (isnamestart((unsigned char)*p)) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t type = 0;
        source_parse_varname(&p, name, &name_len, &type);
        source_skip_space(&p);
        while (*p == ',') {
            p++;
            ne = bc_nest_find(cs, NEST_FOR);
            if (!ne) {
                bc_set_error(cs, "NEXT without matching FOR");
                *pp = p;
                return;
            }
            source_emit_for_next_close(cs, ne);
            source_skip_space(&p);
            if (isnamestart((unsigned char)*p)) {
                source_parse_varname(&p, name, &name_len, &type);
                source_skip_space(&p);
            }
        }
    }
    *pp = p;
}

static int source_parse_file_number(BCCompiler * cs, const char ** pp, int * fnbr) {
    const char * p = *pp;
    char * end = NULL;
    long value;

    source_skip_space(&p);
    if (*p != '#') {
        bc_set_error(cs, "Expected file number");
        *pp = p;
        return 0;
    }
    p++;
    source_skip_space(&p);
    if (!isdigit((unsigned char)*p)) {
        bc_set_error(cs, "Expected file number");
        *pp = p;
        return 0;
    }

    value = strtol(p, &end, 10);
    if (value < 1 || value > MAXOPENFILES) {
        bc_set_error(cs, "File number");
        *pp = end;
        return 0;
    }
    *fnbr = (int)value;
    *pp = end;
    return 1;
}

static void source_emit_file_print_expr(BCSourceFrontend * fe, BCCompiler * cs,
                                        const char ** pp, int fnbr) {
    uint8_t type = source_parse_expression(fe, cs, pp);
    uint16_t sysid;
    uint8_t aux[2];

    if (cs->has_error) return;
    switch (type & (T_INT | T_NBR | T_STR)) {
    case T_INT:
        sysid = BC_SYS_FILE_PRINT_INT;
        break;
    case T_NBR:
        sysid = BC_SYS_FILE_PRINT_FLT;
        break;
    case T_STR:
        sysid = BC_SYS_FILE_PRINT_STR;
        break;
    default:
        bc_set_error(cs, "Invalid PRINT # expression");
        return;
    }
    aux[0] = (uint8_t)(fnbr & 0xFF);
    aux[1] = (uint8_t)(fnbr >> 8);
    source_emit_syscall(cs, sysid, 1, aux, 2);
}

static void source_compile_file_print(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    int fnbr = 0;
    int suppress_newline = 0;

    if (!source_parse_file_number(cs, &p, &fnbr)) {
        *pp = p;
        return;
    }
    source_skip_space(&p);
    if (*p == ',' || *p == ';') p++;
    {
        uint8_t aux[2] = {(uint8_t)(fnbr & 0xFF), (uint8_t)(fnbr >> 8)};
        source_emit_syscall(cs, BC_SYS_FILE_PRINT_BEGIN, 0, aux, 2);
    }

    while (*p && *p != '\'') {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') break;
        if (*p == ';') {
            suppress_newline = 1;
            p++;
            continue;
        }
        if (*p == ',') {
            uint16_t tab = bc_add_constant_string(cs, (const uint8_t *)"\t", 1);
            bc_emit_byte(cs, OP_PUSH_STR);
            bc_emit_u16(cs, tab);
            {
                uint8_t aux[2] = {(uint8_t)(fnbr & 0xFF), (uint8_t)(fnbr >> 8)};
                source_emit_syscall(cs, BC_SYS_FILE_PRINT_STR, 1, aux, 2);
            }
            suppress_newline = 1;
            p++;
            continue;
        }

        suppress_newline = 0;
        source_emit_file_print_expr(fe, cs, &p, fnbr);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        source_skip_space(&p);
        if (*p == ',' || *p == ';') continue;
        break;
    }

    if (!suppress_newline) {
        uint8_t aux[2] = {(uint8_t)(fnbr & 0xFF), (uint8_t)(fnbr >> 8)};
        source_emit_syscall(cs, BC_SYS_FILE_PRINT_NEWLINE, 0, aux, 2);
    }
    source_emit_syscall_noaux(cs, BC_SYS_FILE_PRINT_END, 0);
    *pp = p;
}

static void source_compile_print(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    int suppress_newline = 0;

    source_skip_space(&p);
    if (*p == '#') {
        source_compile_file_print(fe, cs, &p);
        *pp = p;
        return;
    }

    while (*p && *p != '\'') {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') break;
        if (*p == ';') {
            suppress_newline = 1;
            p++;
            continue;
        }
        if (*p == ',') {
            bc_emit_byte(cs, OP_PRINT_TAB);
            suppress_newline = 1;
            p++;
            continue;
        }

        /* @(x,y) — move the text cursor to pixel (x,y). PRINT-only
         * syntax; fun_at on the interpreter side rejects it elsewhere.
         * Emit a PRINT_AT syscall and loop back — @ doesn't contribute
         * output, it just has the side effect of setting CurrentX/Y so
         * the next argument's glyphs land there. Optional third arg
         * (PrintPixelMode) is accepted and ignored: the VM's canvas
         * path doesn't implement inverse/underline modes yet, but we
         * swallow it so programs written for the device still compile. */
        if (*p == '@') {
            p++;
            source_skip_space(&p);
            if (*p != '(') {
                bc_set_error(cs, "Expected '(' after @");
                *pp = p;
                return;
            }
            p++;
            uint8_t xt = source_parse_expression(fe, cs, &p);
            if (cs->has_error) {
                *pp = p;
                return;
            }
            source_emit_int_conversion(cs, xt);
            source_skip_space(&p);
            if (*p != ',') {
                bc_set_error(cs, "Expected ',' after x in @(x,y)");
                *pp = p;
                return;
            }
            p++;
            uint8_t yt = source_parse_expression(fe, cs, &p);
            if (cs->has_error) {
                *pp = p;
                return;
            }
            source_emit_int_conversion(cs, yt);
            source_skip_space(&p);
            if (*p == ',') {
                /* PrintPixelMode — parse and discard (see above) */
                p++;
                uint8_t mt = source_parse_expression(fe, cs, &p);
                if (cs->has_error) {
                    *pp = p;
                    return;
                }
                source_emit_int_conversion(cs, mt);
                bc_emit_byte(cs, OP_POP);
                source_skip_space(&p);
            }
            if (*p != ')') {
                bc_set_error(cs, "Expected ')' in @(x,y)");
                *pp = p;
                return;
            }
            p++;
            source_emit_syscall_noaux(cs, BC_SYS_PRINT_AT, 0);
            suppress_newline = 1; /* @ alone shouldn't emit a newline */
            source_skip_space(&p);
            if (*p == ',' || *p == ';') continue;
            /* No separator after @(x,y) — the next token is the value
             * to print at that position. Fall through to the normal
             * expression path, which reads it on the next loop turn. */
            continue;
        }

        suppress_newline = 0;
        uint8_t type = source_parse_expression_n(fe, cs, &p);
        if (cs->has_error) {
            *pp = p;
            return;
        }

        uint8_t op;
        switch (type & (T_INT | T_NBR | T_STR | BC_T_NUM)) {
        case BC_T_NUM:
            op = OP_PRINT_NUM;
            break;
        case T_INT:
            op = OP_PRINT_INT;
            break;
        case T_NBR:
            op = OP_PRINT_FLT;
            break;
        case T_STR:
            op = OP_PRINT_STR;
            break;
        default:
            op = OP_PRINT_INT;
            break;
        }
        bc_emit_byte(cs, op);
        bc_emit_byte(cs, PRINT_NO_NEWLINE);
        source_skip_space(&p);
        /* PRINT items may be separated by ';' , ',' or just whitespace, and may
         * mix string literals, variables, and expressions. The loop head
         * handles ';' and ',' (and '@'); anything that is not end-of-statement
         * is the next whitespace-separated item, so loop back and parse it.
         * (This also covers MMBasic's "a""b" adjacent-string concatenation,
         * since the tokenizer splits it into two string literals.) The
         * trailing-newline rule applies only after the last item, so don't
         * suppress here. */
        if (*p == '\0' || *p == '\'' || *p == ':') break;
        continue;
    }

    if (!suppress_newline) bc_emit_byte(cs, OP_PRINT_NEWLINE);
    *pp = p;
}

/* Does a GOTO, GOSUB or ON target end at p (the end of the statement, the
 * next target of a list, or an ELSE)? */
static int source_target_ends(const char * p) {
    source_skip_space(&p);
    return *p == '\0' || *p == ':' || *p == '\'' || *p == ',' || source_keyword(&p, "ELSE");
}

/* An integer expression for a line, and OP_TARGET to use it as `how`. */
static void source_emit_run_target(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                   uint8_t how) {
    uint8_t type = source_parse_expression(fe, cs, pp);
    if (cs->has_error) return;
    source_emit_int_conversion(cs, type);
    bc_emit_byte(cs, OP_TARGET);
    bc_emit_byte(cs, how);
    cs->run_targets = 1;
}

/* Helper for GOTO / GOSUB / ON: a label name, as in the interpreter, if the
 * target starts like a name, and otherwise a line number. A label or a
 * line written as a number emits the jump opcode + a 4-byte absolute offset
 * patched in place if the target is already known, otherwise queues a
 * fixup resolved at end-of-compile. A line given by an expression is
 * looked up when the statement runs. */
static int source_emit_jump_to_target(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                      uint8_t opcode, const char * what) {
    const char * p = *pp;
    source_skip_space(&p);
    if (isdigit((unsigned char)*p)) {
        const char * q = p;
        int lineno = source_parse_line_number(&q);
        if (lineno >= 0 && lineno <= 0xFFFF && source_target_ends(q)) {
            source_emit_abs_jump(cs, opcode, lineno);
            *pp = q;
            return 1;
        }
    }
    if (isalpha((unsigned char)*p) || *p == '_') {
        char name[BC_MAX_LABEL_NAME + 1];
        int n = 0;
        while ((isalnum((unsigned char)*p) || *p == '_' || *p == '.') &&
               n < BC_MAX_LABEL_NAME) {
            name[n++] = *p++;
        }
        name[n] = '\0';
        if (source_label_too_long(cs, p)) {
            *pp = p;
            return 0;
        }
        bc_emit_byte(cs, opcode);
        uint32_t patch = cs->code_len;
        bc_emit_u32(cs, 0);
        uint32_t target = bc_labelmap_lookup(cs, name);
        if (target != 0xFFFFFFFF) {
            bc_patch_u32(cs, patch, target);
        } else {
            bc_add_fixup_label(cs, patch, name, 4, 0);
        }
        *pp = p;
        return 1;
    }
    if (*p == '\0' || *p == '\'' || *p == ':') {
        bc_set_error(cs, "Expected line number or label after %s", what);
        *pp = p;
        return 0;
    }
    source_emit_run_target(fe, cs, &p, opcode == OP_GOSUB ? BC_TARGET_GOSUB : BC_TARGET_GOTO);
    *pp = p;
    return !cs->has_error;
}

static void source_compile_goto(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    source_emit_jump_to_target(fe, cs, pp, OP_JMP_ABS, "GOTO");
}

static void source_compile_gosub(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    source_emit_jump_to_target(fe, cs, pp, OP_GOSUB, "GOSUB");
}

/* `ON expr GOTO|GOSUB t1, t2, ...` — evaluate expr (1-based); branch to the
 * matching target, or fall through if it is 0 or out of range. For GOSUB the
 * subroutine returns to the statement following the ON. */
static void source_compile_on(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    const char * goto_kw = source_find_keyword_outside_string(p, "GOTO");
    const char * gosub_kw = source_find_keyword_outside_string(p, "GOSUB");
    const char * kw;
    int is_gosub;
    if (gosub_kw && (!goto_kw || gosub_kw < goto_kw)) {
        kw = gosub_kw;
        is_gosub = 1;
    } else {
        kw = goto_kw;
        is_gosub = 0;
    }
    if (!kw) {
        bc_set_error(cs, "Expected GOTO or GOSUB after ON");
        *pp = p;
        return;
    }

    char idx_expr[STRINGSIZE + 1];
    size_t idx_len = (size_t)(kw - p);
    if (idx_len > STRINGSIZE) idx_len = STRINGSIZE;
    memcpy(idx_expr, p, idx_len);
    idx_expr[idx_len] = '\0';

    int is_local = (cs->current_subfun >= 0);
    uint16_t slot = is_local ? source_alloc_hidden_local(cs, T_INT)
                             : source_alloc_hidden_slot(cs, T_INT);
    const char * ep = idx_expr;
    uint8_t etype = source_parse_condition(fe, cs, &ep);
    if (cs->has_error) {
        *pp = p;
        return;
    }
    if (etype == T_STR) {
        bc_set_error(cs, "ON requires a numeric index");
        *pp = p;
        return;
    }
    source_emit_store_converted(cs, slot, T_INT, etype, is_local);

    /* Runtime range check: the interpreter evaluates the index with
     * getint(...,0,255), so an index outside 0..255 is an error (whereas 0 or
     * an in-range value past the target list simply falls through). */
    bc_emit_load_var(cs, slot, T_INT, is_local);
    bc_emit_byte(cs, OP_PUSH_ZERO);
    source_emit_cmp_op(cs, OP_LT_I);
    bc_emit_load_var(cs, slot, T_INT, is_local);
    bc_emit_byte(cs, OP_PUSH_INT);
    bc_emit_i64(cs, 255);
    source_emit_cmp_op(cs, OP_GT_I);
    bc_emit_byte(cs, OP_OR);
    uint32_t in_range = source_emit_jmp_placeholder(cs, OP_JZ);
    {
        const char * msg = "ON value invalid (valid is 0 to 255)";
        uint16_t midx = bc_add_constant_string(cs, (const uint8_t *)msg, (int)strlen(msg));
        bc_emit_byte(cs, OP_PUSH_STR);
        bc_emit_u16(cs, midx);
        bc_emit_byte(cs, OP_ERROR_S);
    }
    source_patch_jmp_here(cs, in_range);

    p = kw + (is_gosub ? 5 : 4);

    uint32_t end_fixups[64];
    int end_count = 0;
    int64_t idx = 1;
    while (!cs->has_error) {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'' || *p == ':') {
            bc_set_error(cs, "Syntax"); /* no target, or none after a comma, as the interpreter says */
            break;
        }

        bc_emit_load_var(cs, slot, T_INT, is_local);
        bc_emit_byte(cs, OP_PUSH_INT);
        bc_emit_i64(cs, idx);
        source_emit_cmp_op(cs, OP_EQ_I);
        uint32_t skip = source_emit_jmp_placeholder(cs, OP_JZ);

        source_emit_jump_to_target(fe, cs, &p, is_gosub ? OP_GOSUB : OP_JMP_ABS, "ON");
        if (is_gosub && end_count < 64)
            end_fixups[end_count++] = source_emit_jmp_placeholder(cs, OP_JMP);
        source_patch_jmp_here(cs, skip);

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
        idx++;
    }

    for (int i = 0; i < end_count; i++)
        source_patch_jmp_here(cs, end_fixups[i]);

    *pp = p;
}

static void source_compile_const(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;

    while (!cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t vtype = 0;
        if (!source_parse_varname(&p, name, &name_len, &vtype)) {
            bc_set_error(cs, "Expected name in CONST");
            *pp = p;
            return;
        }

        source_skip_space(&p);
        if (*p != '=') {
            bc_set_error(cs, "Expected = in CONST");
            *pp = p;
            return;
        }
        p++;

        uint32_t expr_start = cs->code_len;
        uint8_t etype = source_parse_expression(fe, cs, &p);
        if (cs->has_error) {
            *pp = p;
            return;
        }
        if (vtype == 0) vtype = etype;

        if ((vtype & T_STR) && !(etype & T_STR)) {
            bc_set_error(cs, "Cannot assign numeric expression to string constant");
            *pp = p;
            return;
        }
        if (!(vtype & T_STR) && (etype & T_STR)) {
            bc_set_error(cs, "Cannot assign string expression to numeric constant");
            *pp = p;
            return;
        }
        uint16_t slot = source_declare_global(cs, name, name_len, vtype, 1, 0, 0);
        if (slot == 0xFFFF) {
            *pp = p;
            return;
        }

        /* Constant inlining: if the expression is a simple literal, record
         * the value in the slot and elide the store.  Every subsequent
         * LOAD of this slot will emit PUSH_INT/PUSH_FLT instead. */
        uint32_t expr_len = cs->code_len - expr_start;
        if (expr_len == 9 && cs->code[expr_start] == OP_PUSH_INT &&
            (vtype & T_INT)) {
            int64_t val;
            memcpy(&val, &cs->code[expr_start + 1], sizeof(val));
            cs->slots[slot].is_const = 1;
            cs->slots[slot].const_ival = val;
            source_truncate_code(cs, expr_start); /* roll back — no runtime code needed */
        } else if (expr_len == 9 && cs->code[expr_start] == OP_PUSH_FLT &&
                   (vtype & T_NBR)) {
            double val;
            memcpy(&val, &cs->code[expr_start + 1], sizeof(val));
            cs->slots[slot].is_const = 1;
            cs->slots[slot].const_fval = val;
            source_truncate_code(cs, expr_start);
        } else {
            source_emit_store_converted(cs, slot, vtype, etype, 0);
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    *pp = p;
}

// Peek ahead on a DIM-arg sub-expression to see if its AS clause references
// a registered struct type.  Returns struct_idx on hit, -1 otherwise.  Does
// not consume p.  Used so source_compile_dim can decide whether to bridge.
static int source_peek_dim_struct_type(const char * p) {
    while (*p && *p != ',' && *p != '\'' && *p != '\n') {
        if ((p[0] == 'A' || p[0] == 'a') && (p[1] == 'S' || p[1] == 's') &&
            !isnamechar((unsigned char)p[2])) {
            const char * q = p + 2;
            while (*q == ' ' || *q == '\t') q++;
            if (strncasecmp(q, "INTEGER", 7) == 0 && !isnamechar((unsigned char)q[7])) return -1;
            if (strncasecmp(q, "FLOAT", 5) == 0 && !isnamechar((unsigned char)q[5])) return -1;
            if (strncasecmp(q, "STRING", 6) == 0 && !isnamechar((unsigned char)q[6])) return -1;
            if (isnamestart((unsigned char)*q)) return FindStructType((unsigned char *)q);
            return -1;
        }
        p++;
    }
    return -1;
}

static void source_bridge_because(const char * why, size_t len) {
    if (source_bridge_why[0]) return;
    if (len >= sizeof(source_bridge_why)) len = sizeof(source_bridge_why) - 1;
    memcpy(source_bridge_why, why, len);
    source_bridge_why[len] = 0;
}

/* An interpreter function the compiler calls through the bridge */
static void source_bridge_because_fun(int tok_idx) {
    const char * name = (const char *)tokentbl[tok_idx].name;
    size_t len = strlen(name);
    if (len > 1 && name[len - 1] == '(') len--;
    source_bridge_because(name, len);
}

/* A statement the compiler hands to the interpreter: its first word */
static void source_bridge_because_stmt(const char * stmt) {
    while (*stmt == ' ' || *stmt == '\t') stmt++;
    size_t len = 0;
    while (stmt[len] && stmt[len] != ' ' && stmt[len] != '(' && stmt[len] != '=') len++;
    source_bridge_because(stmt, len);
}

/* Tokenise inpbuf into tknbuf as the interpreter does. An error the
 * tokeniser raises is caught, and its message left in msg. */
static int source_tokenise_quietly(char * msg, size_t msg_len) {
    jmp_buf saved_err_next;
    char saved_errmsg[MAXERRMSG];
    const int saved_skip = OptionErrorSkip, saved_errno = MMerrno;
    volatile int ok = 0;
    memcpy(saved_err_next, ErrNext, sizeof(jmp_buf));
    memcpy(saved_errmsg, MMErrMsg, MAXERRMSG);
    OptionErrorSkip = 1; /* error() goes back to ErrNext without a word */
    if (setjmp(ErrNext) == 0) {
        tokenise(1);
        ok = 1;
    } else {
        snprintf(msg, msg_len, "%s", MMErrMsg);
    }
    OptionErrorSkip = saved_skip;
    MMerrno = saved_errno;
    memcpy(MMErrMsg, saved_errmsg, MAXERRMSG);
    memcpy(ErrNext, saved_err_next, sizeof(jmp_buf));
    return ok;
}

/* Emit a BRIDGE_CMD that runs stmt in the interpreter. Returns 0, with the
 * reason in msg, when the interpreter's tokeniser does not take it. */
static int source_try_bridge_stmt(BCCompiler * cs, const char * stmt, char * msg, size_t msg_len) {
    unsigned char saved_inpbuf[STRINGSIZE];
    unsigned char saved_tknbuf[STRINGSIZE];
    memcpy(saved_inpbuf, inpbuf, STRINGSIZE);
    memcpy(saved_tknbuf, tknbuf, STRINGSIZE);

    size_t slen = strlen(stmt);
    if (slen >= STRINGSIZE) slen = STRINGSIZE - 1;
    memcpy(inpbuf, stmt, slen);
    inpbuf[slen] = 0;

    int ok = source_tokenise_quietly(msg, msg_len);
    if (ok) {
        unsigned char * tp = tknbuf;
        while (*tp) {
            if (*tp == T_LINENBR) {
                tp += 3;
                continue;
            }
            tp++;
        }
        uint16_t tok_len = (uint16_t)(tp - tknbuf);
        if (tok_len < 2) {
            snprintf(msg, msg_len, "Unable to tokenise statement");
            ok = 0;
        } else {
            source_bridge_because_stmt(stmt);
            bc_note_bridge_site(cs);
            bc_emit_byte(cs, OP_BRIDGE_CMD);
            bc_emit_u16(cs, tok_len);
            for (uint16_t i = 0; i < tok_len; i++) bc_emit_byte(cs, tknbuf[i]);
        }
    }

    memcpy(inpbuf, saved_inpbuf, STRINGSIZE);
    memcpy(tknbuf, saved_tknbuf, STRINGSIZE);
    return ok;
}

// Tokenize a statement through MMBasic's tokeniser and emit a BRIDGE_CMD
// with the resulting bytes, for a statement the interpreter runs (DIM of a
// struct, OPTION, …).
static void source_emit_bridge_for_stmt(BCCompiler * cs, const char * stmt) {
    char msg[MAXERRMSG];
    if (!source_try_bridge_stmt(cs, stmt, msg, sizeof(msg))) bc_set_error(cs, "%s", msg);
}

/* Emit op, field, then the length and tokens of the expression expr, for
 * the interpreter to evaluate: a bridge (bridge set), counted as one, or a
 * check of a value. Returns 0, with the reason in msg, when the
 * interpreter's tokeniser does not take it. */
static int source_emit_expr_text(BCCompiler * cs, const char * expr, uint8_t op, uint16_t field, int bridge,
                                 char * msg, size_t msg_len) {
    unsigned char saved_inpbuf[STRINGSIZE];
    unsigned char saved_tknbuf[STRINGSIZE];
    memcpy(saved_inpbuf, inpbuf, STRINGSIZE);
    memcpy(saved_tknbuf, tknbuf, STRINGSIZE);

    /* "?" makes the tokeniser take what follows as an expression; its two
     * bytes of PRINT are left out */
    size_t len = strlen(expr);
    if (len > STRINGSIZE - 2) len = STRINGSIZE - 2;
    inpbuf[0] = '?';
    memcpy(inpbuf + 1, expr, len);
    inpbuf[len + 1] = 0;

    int ok = source_tokenise_quietly(msg, msg_len);
    if (ok) {
        unsigned char * start = tknbuf + 2;
        unsigned char * tp = start;
        while (*tp) {
            if (*tp == T_LINENBR) {
                tp += 3;
                continue;
            }
            tp++;
        }
        uint16_t tok_len = (uint16_t)(tp - start);
        if (bridge) {
            source_bridge_because("expression", 10);
            bc_note_bridge_site(cs);
        } else {
            bc_note_text_site(cs);
        }
        bc_emit_byte(cs, op);
        bc_emit_u16(cs, field);
        bc_emit_u16(cs, tok_len);
        for (uint16_t i = 0; i < tok_len; i++) bc_emit_byte(cs, start[i]);
    }

    memcpy(inpbuf, saved_inpbuf, STRINGSIZE);
    memcpy(tknbuf, saved_tknbuf, STRINGSIZE);
    return ok;
}

/* Emit a BRIDGE_FUN that has the interpreter evaluate the expression expr
 * to a value of type type. Returns 0, with the reason in msg, when the
 * interpreter's tokeniser does not take it. */
static int source_try_bridge_expr(BCCompiler * cs, const char * expr, uint8_t type, char * msg, size_t msg_len) {
    const uint8_t op = type == T_STR ? OP_BRIDGE_FUN_S : type == T_INT ? OP_BRIDGE_FUN_I
                                                                       : OP_BRIDGE_FUN_F;
    return source_emit_expr_text(cs, expr, op, BC_BRIDGE_EVAL, 1, msg, msg_len);
}

/* OPTION COMPILE SHADOW. Where the compiled code has a value (an
 * assignment's right-hand side, a condition, FOR's start, limit and step,
 * INC's amount, a drawing command's argument), OP_SHADOW has the
 * interpreter evaluate the text it was compiled from and stops the program
 * at the first bit that differs. Not where the text holds a call a second
 * evaluation would make again, with another value or effect (a FUNCTION,
 * RND, TIMER, INKEY$, KEYDOWN, PIN, DATE$, TIME$, MM.INFO), or a bridge,
 * which the interpreter evaluates already; nor
 * in a '!FAST loop, which becomes register code. */
static int source_shadow_wanted(const BCSourceFrontend * fe, const BCCompiler * cs, const SourceShadowMark * m) {
    return cs->shadow && !cs->has_error && !fe->fast_next_loop && cs->bridges == m->bridges &&
           cs->shadow_impure == m->impure;
}

/* A number or string written out, compiled to a constant: nothing to check. */
static int source_shadow_is_literal(const BCCompiler * cs, uint32_t code, const char * expr, size_t len) {
    if (code >= cs->code_len) return 0;
    const uint8_t op = cs->code[code];
    const uint32_t n = cs->code_len - code;
    if (expr[0] == '"') {
        const char * q = strchr(expr + 1, '"');
        return op == OP_PUSH_STR && n == 3 && q && (size_t)(q - expr) == len - 1;
    }
    if (!((op == OP_PUSH_INT || op == OP_PUSH_FLT) && n == 9) && !((op == OP_PUSH_ZERO || op == OP_PUSH_ONE) && n == 1))
        return 0;
    for (size_t i = 0; i < len; i++)
        if (!isdigit((unsigned char)expr[i]) && expr[i] != '.') return 0;
    return 1;
}

static void source_shadow_check(const BCSourceFrontend * fe, BCCompiler * cs, const SourceShadowMark * m,
                                const char * end, uint16_t kind) {
    if (!source_shadow_wanted(fe, cs, m)) return;
    const char * start = m->text;
    source_skip_space(&start);
    if (!end) end = start + strlen(start);
    if (end <= start) return;
    size_t len = (size_t)(end - start);
    while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\t')) len--;
    if (len == 0 || len > STRINGSIZE - 2) return;
    char expr[STRINGSIZE];
    memcpy(expr, start, len);
    expr[len] = 0;
    if (source_shadow_is_literal(cs, m->code, expr, len)) return;
    char msg[MAXERRMSG];
    source_emit_expr_text(cs, expr, OP_SHADOW, kind, 0, msg, sizeof(msg)); /* (none, if it does not tokenise) */
}

/* The value of type etype just compiled from the text at m, to end, as
 * want (T_INT, T_NBR or T_STR) and checked under OPTION COMPILE SHADOW.
 * Returns the type now on the stack: etype unless it was converted. */
static uint8_t source_shadow_value(const BCSourceFrontend * fe, BCCompiler * cs, const SourceShadowMark * m,
                                   const char * end, uint8_t etype, uint8_t want) {
    if (!source_shadow_wanted(fe, cs, m)) return etype;
    if (want == T_STR) {
        if (etype != T_STR) return etype;
    } else if (etype == T_INT || etype == T_NBR) {
        if (etype != want) bc_emit_byte(cs, want == T_INT ? OP_CVT_F2I : OP_CVT_I2F);
        etype = want;
    } else {
        return etype;
    }
    source_shadow_check(fe, cs, m, end, etype);
    return etype;
}

static int source_stmt_contains_ctrlval_call(const char * stmt) {
    const char * p = stmt;
    int in_str = 0;
    source_skip_space(&p);
    if (strncasecmp(p, "REM", 3) == 0 && !isnamechar((unsigned char)p[3])) return 0;
    while (*p && *p != '\n') {
        if (*p == '"') {
            in_str = !in_str;
            p++;
            continue;
        }
        if (!in_str && *p == '\'') break;
        if (!in_str && strncasecmp(p, "CTRLVAL", 7) == 0) {
            const char prev = (p == stmt) ? '\0' : p[-1];
            const char * q = p + 7;
            while (*q == ' ' || *q == '\t') q++;
            if (!isnamechar((unsigned char)prev) && *q == '(') return 1;
        }
        p++;
    }
    return 0;
}

static int source_text_has_string_signal(const char * text) {
    const char * p = text;
    while (*p && *p != '\n') {
        if (*p == '"') return 1;
        if (*p == '\'') break;
        if (*p == '$') return 1;
        p++;
    }
    return 0;
}

static size_t source_stmt_len_before_comment(const char * stmt) {
    const char * p = stmt;
    int in_str = 0;
    while (*p && *p != '\n') {
        if (*p == '"') {
            in_str = !in_str;
        } else if (!in_str && *p == '\'') {
            break;
        }
        p++;
    }
    return (size_t)(p - stmt);
}

// Phase 13: DIM arg contains `(` sized array but no `AS <struct>` and no
// `LENGTH`.  Used with fe->uses_struct_extract_insert to bridge these DIMs
// so their storage is the interpreter's contiguous memory, matching what cmd_struct
// EXTRACT/INSERT assumes when it memcpys into/out of the destination array.
static int source_peek_dim_has_sized_array(const char * p) {
    /* Skip leading whitespace */
    while (*p == ' ' || *p == '\t') p++;
    /* Skip the variable name (may include `.` for struct field-like names) */
    while (isnamechar((unsigned char)*p) || *p == '.') p++;
    /* Skip the optional type suffix */
    if (*p == '$' || *p == '%' || *p == '!') p++;
    /* Optional whitespace before the subscript parens */
    while (*p == ' ' || *p == '\t') p++;
    /* The subscript is `(...)` immediately after the name+suffix.  Any
     * `(` further on belongs to an init expression (`= Square%(n)`) or
     * AS clause, not a sized-array decl. */
    if (*p != '(') return 0;
    const char * q = p + 1;
    while (*q == ' ' || *q == '\t') q++;
    return (*q != ')');
}

static void source_emit_arr_init(BCCompiler * cs, uint8_t flags, uint16_t slot, int k) {
    bc_emit_byte(cs, OP_ARR_INIT);
    bc_emit_byte(cs, flags);
    bc_emit_u16(cs, slot);
    bc_emit_u16(cs, (uint16_t)k);
}

/* An array's initialiser in DIM, LOCAL or STATIC, *pp at the '='. As in the
 * interpreter, `= (v0, v1, ...)` fills every element in storage order and
 * must give exactly one value each; `= v` sets the first element only.
 * Returns 0 after a compile error. */
static int source_compile_array_init(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                     uint16_t slot, int is_local, uint8_t vtype) {
    const char * p = *pp;
    uint8_t flags = is_local ? BC_ARR_INIT_LOCAL : 0;
    p++;
    source_skip_space(&p);
    int list = (*p == '(');
    if (list) p++;
    int k = 0;
    while (!cs->has_error) {
        uint8_t etype = source_parse_expression(fe, cs, &p);
        if ((vtype & T_STR) && !(etype & T_STR)) {
            bc_set_error(cs, "Type mismatch in DIM initializer (expected string)");
            *pp = p;
            return 0;
        }
        if (!(vtype & T_STR) && (etype & T_STR)) {
            bc_set_error(cs, "Type mismatch in DIM initializer (expected numeric)");
            *pp = p;
            return 0;
        }
        if (vtype == T_INT)
            source_emit_int_conversion(cs, etype);
        else if (vtype == T_NBR)
            source_emit_float_conversion(cs, etype);
        source_emit_arr_init(cs, flags, slot, k++);
        if (!list) break;
        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }
    if (list) {
        if (*p != ')') {
            bc_set_error(cs, "Number of initialising values");
            *pp = p;
            return 0;
        }
        p++;
        source_emit_arr_init(cs, flags | BC_ARR_INIT_END, slot, k);
    }
    *pp = p;
    return !cs->has_error;
}

static void source_compile_dim(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    uint8_t forced_type = 0;

    source_skip_space(&p);
    if (strncasecmp(p, "INTEGER", 7) == 0 && !isnamechar((unsigned char)p[7])) {
        forced_type = T_INT;
        p += 7;
    } else if (strncasecmp(p, "FLOAT", 5) == 0 && !isnamechar((unsigned char)p[5])) {
        forced_type = T_NBR;
        p += 5;
    } else if (strncasecmp(p, "STRING", 6) == 0 && !isnamechar((unsigned char)p[6])) {
        forced_type = T_STR;
        p += 6;
    }

    // If any DIM-arg uses `AS <structname>`, delegate the whole statement to
    // the interpreter: we still have to register the slot in cs->slots (so
    // later pt.x accesses resolve) but the actual allocation and initialisation
    // happens via cmd_dim under BRIDGE_CMD.  Phase 1 doesn't handle mixed-kind
    // DIMs (scalar + struct on one line) — bridge still works in that case,
    // but the non-struct slots won't get the native OP_DIM_ARR_* fast path.
    {
        const char * peek = p;
        int needs_bridge = 0;
        while (*peek && *peek != '\n') {
            if (source_peek_dim_struct_type(peek) >= 0) {
                needs_bridge = 1;
                break;
            }
            while (*peek && *peek != ',') peek++;
            if (*peek == ',') peek++;
        }
        /* Phase 13: DIM with an explicit LENGTH clause (`DIM s$(n) LENGTH m`)
         * isn't modelled by our native DIM compiler — bridge the whole line
         * to cmd_dim which handles LENGTH natively.  Substring scan is fine
         * since `LENGTH` never appears inside a struct type name. */
        if (!needs_bridge) {
            const char * scan = p;
            int in_str = 0;
            while (*scan && *scan != '\n' && *scan != '\'') {
                if (*scan == '"') {
                    in_str = !in_str;
                    scan++;
                    continue;
                }
                if (!in_str && (scan[0] == 'L' || scan[0] == 'l') &&
                    strncasecmp(scan, "LENGTH", 6) == 0 &&
                    (scan == p || !isnamechar((unsigned char)scan[-1])) &&
                    !isnamechar((unsigned char)scan[6])) {
                    needs_bridge = 1;
                    break;
                }
                scan++;
            }
        }
        /* Phase 13: if the program uses STRUCT EXTRACT or STRUCT INSERT, any
         * DIM that allocates a non-struct sized array goes through the bridge
         * so the storage lives in the interpreter's contiguous layout. */
        if (!needs_bridge && fe && fe->uses_struct_extract_insert) {
            const char * peek_arr = p;
            while (*peek_arr && *peek_arr != '\n') {
                if (source_peek_dim_has_sized_array(peek_arr)) {
                    needs_bridge = 1;
                    break;
                }
                while (*peek_arr && *peek_arr != ',') peek_arr++;
                if (*peek_arr == ',') peek_arr++;
            }
        }

        /* All sized-array DIMs go through the bridge so that bridged
         * commands (GUI BITMAP, Play tone, etc. that re-resolve names
         * via findvar) see the array in the interpreter's variables.  After the bridge,
         * sync_mmbasic_to_vm adopts the interpreter's pointer into
         * vm->arrays[i].data and OP_LOAD/STORE_ARR_* read/write the
         * shared buffer.  Native (VM-only) sized arrays would be
         * invisible to bridged commands, so this is correctness, not
         * just convenience. */
        if (!needs_bridge) {
            const char * peek_arr = p;
            while (*peek_arr && *peek_arr != '\n') {
                if (source_peek_dim_has_sized_array(peek_arr)) {
                    needs_bridge = 1;
                    break;
                }
                while (*peek_arr && *peek_arr != ',') peek_arr++;
                if (*peek_arr == ',') peek_arr++;
            }
        }

        if (needs_bridge) {
            // Register each arg's slot with T_STRUCT + struct_idx (or skip
            // through non-struct args; they just get compile-time resolution
            // later when referenced).  We purposely don't emit any stores
            // here — cmd_dim handles initialisation on the bridge side.
            const char * walk = p;
            while (*walk && *walk != '\n') {
                char name[MAXVARLEN + 1];
                int name_len = 0;
                uint8_t suffix_type = 0;
                if (!source_parse_varname(&walk, name, &name_len, &suffix_type)) break;
                source_skip_space(&walk);
                // Skip over any array subscript `(...)` before looking for AS
                // so `DIM points(5) AS Point` registers the slot correctly.
                int is_array = 0;
                int arr_ndim = 0;
                if (*walk == '(') {
                    is_array = 1;
                    arr_ndim = 1;
                    walk++;
                    int depth = 1;
                    while (*walk && depth > 0) {
                        if (*walk == '(')
                            depth++;
                        else if (*walk == ')') {
                            depth--;
                            if (!depth) break;
                        } else if (*walk == ',' && depth == 1)
                            arr_ndim++;
                        walk++;
                    }
                    if (*walk == ')') walk++;
                    source_skip_space(&walk);
                }
                int sidx = -1;
                uint8_t as_type = source_parse_as_type_clause_ex(&walk, &sidx);
                uint8_t vtype = suffix_type ? suffix_type : (as_type ? as_type : (forced_type ? forced_type : bc_default_type(cs)));
                int implied = as_type != 0 || forced_type != 0;
                if (vtype == T_STRUCT) {
                    uint16_t slot = source_declare_global(cs, name, name_len, vtype, 1, is_array, 0);
                    if (slot != 0xFFFF) {
                        cs->slots[slot].struct_idx = (int16_t)sidx;
                        cs->slots[slot].ndims = (uint8_t)arr_ndim;
                    }
                } else if (is_array) {
                    /* Phase 13: a bridged DIM that allocates a non-struct
                     * array (e.g. `DIM s$(n) LENGTH m`) still needs the slot
                     * registered so later VM references emit the right
                     * OP_LOAD_ARR_* opcode.  cmd_dim owns the allocation on
                     * the bridge side; here we just claim the slot and tag
                     * it as an array of the right type. */
                    uint16_t slot = source_declare_global(cs, name, name_len, vtype, implied, 1, 0);
                    if (slot != 0xFFFF) cs->slots[slot].ndims = (uint8_t)arr_ndim;
                } else {
                    /* A scalar on the same line takes the line's type, as
                     * it does in cmd_dim. */
                    source_declare_global(cs, name, name_len, vtype, implied, 0, 0);
                }
                while (*walk && *walk != ',' && *walk != '\n') walk++;
                if (*walk == ',') walk++;
            }

            // Build the bridge statement "DIM <original args>" and emit.
            char buf[STRINGSIZE];
            int n = snprintf(buf, sizeof(buf), "DIM %s", *pp);
            if (n > 0 && (size_t)n < sizeof(buf)) {
                // Trim trailing comment/newline.
                char * eol = buf;
                while (*eol && *eol != '\n' && *eol != '\'') eol++;
                *eol = 0;
                source_emit_bridge_for_stmt(cs, buf);
            }

            // Advance pp past the DIM args.
            while (*p && *p != '\n' && *p != '\'') p++;
            *pp = p;
            return;
        }
    }

    while (!cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t suffix_type = 0;
        if (!source_parse_varname(&p, name, &name_len, &suffix_type)) {
            bc_set_error(cs, "Expected name in DIM");
            *pp = p;
            return;
        }
        uint8_t vtype = suffix_type ? suffix_type : (forced_type ? forced_type : bc_default_type(cs));
        int implied = forced_type != 0;
        source_skip_space(&p);

        if (*p == '(') {
            p++;
            int ndim = 0;
            while (!cs->has_error) {
                uint8_t dtype = source_parse_expression(fe, cs, &p);
                source_emit_int_conversion(cs, dtype);
                ndim++;
                source_skip_space(&p);
                if (*p != ',') break;
                p++;
            }
            if (*p != ')') {
                bc_set_error(cs, "Expected ')' in DIM");
                *pp = p;
                return;
            }
            p++;
            uint8_t as_type = source_parse_as_type_clause(&p);
            if (as_type && !suffix_type) vtype = as_type;
            if (as_type) implied = 1;

            uint16_t slot = source_declare_global(cs, name, name_len, vtype, implied, 1, 0);
            uint8_t dim_op = (vtype == T_INT) ? OP_DIM_ARR_I : (vtype == T_STR) ? OP_DIM_ARR_S
                                                                                : OP_DIM_ARR_F;
            bc_emit_byte(cs, dim_op);
            bc_emit_u16(cs, slot);
            bc_emit_byte(cs, (uint8_t)ndim);

            source_skip_space(&p);
            if (*p == '=' && !source_compile_array_init(fe, cs, &p, slot, 0, vtype)) {
                *pp = p;
                return;
            }
        } else {
            uint8_t as_type = source_parse_as_type_clause(&p);
            if (as_type && !suffix_type) vtype = as_type;
            if (as_type) implied = 1;
            uint16_t slot = source_declare_global(cs, name, name_len, vtype, implied, 0, 0);

            source_skip_space(&p);
            if (*p == '=') {
                p++;
                uint8_t etype = source_parse_expression(fe, cs, &p);
                if ((vtype & T_STR) && !(etype & T_STR)) {
                    bc_set_error(cs, "Cannot assign numeric expression to string variable");
                    *pp = p;
                    return;
                }
                if (!(vtype & T_STR) && (etype & T_STR)) {
                    bc_set_error(cs, "Cannot assign string expression to numeric variable");
                    *pp = p;
                    return;
                }
                source_emit_store_converted(cs, slot, vtype, etype, 0);
            } else {
                source_emit_default_store(cs, slot, vtype, 0);
            }
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    *pp = p;
}

static void source_compile_data(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;

    while (!cs->has_error) {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') break;
        if (cs->data_count >= BC_MAX_DATA_ITEMS) {
            bc_set_limit_error(cs, "Too many DATA items");
            break;
        }

        BCDataItem * item = &cs->data_pool[cs->data_count];
        item->line = (uint16_t)cs->current_line;
        if (*p == '"') {
            p++;
            const char * start = p;
            while (*p && *p != '"') p++;
            uint16_t cidx;
            if (fe->escape_active) { /* as cmd_read decodes a quoted item */
                char buf[STRINGSIZE + 1];
                int n = source_decode_escapes(cs, start, p, buf, sizeof(buf));
                if (cs->has_error) break;
                cidx = bc_add_constant_string(cs, (const uint8_t *)buf, n);
            } else {
                cidx = bc_add_constant_string(cs, (const uint8_t *)start, (int)(p - start));
            }
            if (*p == '"') p++;
            item->value.i = cidx;
            item->type = T_STR;
            cs->data_count++;
        } else if (*p == '+' || *p == '-' || *p == '.' || isdigit((unsigned char)*p)) {
            char * end = NULL;
            double v = strtod(p, &end);
            if (end == p) {
                bc_set_error(cs, "Invalid DATA value");
                break;
            }
            int is_float = 0;
            for (const char * q = p; q < end; q++) {
                if (*q == '.' || *q == 'e' || *q == 'E') {
                    is_float = 1;
                    break;
                }
            }
            if (is_float) {
                item->value.f = (MMFLOAT)v;
                item->type = T_NBR;
            } else {
                item->value.i = (int64_t)strtoll(p, NULL, 10);
                item->type = T_INT;
            }
            p = end;
            cs->data_count++;
        } else {
            const char * start = p;
            while (*p && *p != ',' && *p != '\'') p++;
            const char * end = p;
            while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
            uint16_t cidx = bc_add_constant_string(cs, (const uint8_t *)start, (int)(end - start));
            item->value.i = cidx;
            item->type = T_STR;
            cs->data_count++;
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    while (*p && *p != '\'') p++;
    *pp = p;
}

static void source_compile_read(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;

    while (!cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t vtype = 0;
        source_skip_space(&p);
        if (!source_parse_varname(&p, name, &name_len, &vtype)) {
            bc_set_error(cs, "Expected variable in READ");
            *pp = p;
            return;
        }
        if (vtype == 0) vtype = source_default_var_type(cs, name, name_len);

        const char * after_name = p;
        source_skip_space(&after_name);
        if (*after_name == '(') {
            p = after_name;
            int ndim = source_parse_array_indices(fe, cs, &p);
            int is_local = 0;
            uint16_t slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);
            if (!is_local && slot != 0xFFFF) bc_slot_make_array(cs, slot);
            bc_emit_byte(cs, (vtype == T_INT) ? OP_READ_I : (vtype == T_STR) ? OP_READ_S
                                                                             : OP_READ_F);
            source_emit_store_array(cs, slot, vtype, is_local, ndim);
        } else {
            p = after_name;
            int is_local = 0;
            uint16_t slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);
            bc_emit_byte(cs, (vtype == T_INT) ? OP_READ_I : (vtype == T_STR) ? OP_READ_S
                                                                             : OP_READ_F);
            bc_emit_store_var(cs, slot, vtype, is_local);
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    *pp = p;
}

static void source_compile_inc(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t vtype = 0;
    if (!source_parse_varname(&p, name, &name_len, &vtype)) {
        bc_set_error(cs, "Expected variable in INC");
        *pp = p;
        return;
    }
    if (vtype == 0) vtype = source_default_var_type(cs, name, name_len);
    if (vtype == T_STR) {
        /* INC s$, t$ appends; without the string to append the interpreter
         * raises its error when the statement runs */
        const char * q = p;
        int depth = 0, in_str = 0;
        while (*q && (in_str || depth || (*q != ',' && *q != ':' && *q != '\''))) {
            if (*q == '"') in_str = !in_str;
            if (!in_str && *q == '(') depth++;
            if (!in_str && *q == ')') depth--;
            q++;
        }
        if (*q != ',') {
            char tmp[STRINGSIZE];
            size_t len = (size_t)(q - *pp);
            if (len > STRINGSIZE - 5) len = STRINGSIZE - 5;
            memcpy(tmp, "INC ", 4);
            memcpy(tmp + 4, *pp, len);
            tmp[4 + len] = 0;
            source_emit_bridge_for_stmt(cs, tmp);
            *pp = q;
            return;
        }
    }

    int is_local = 0;
    uint16_t slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);

    source_skip_space(&p);
    /* INC arr(i, j) [, delta] — array-element form.  Compiles like
     * `arr(i,j) = arr(i,j) + delta` so the indices are re-evaluated for
     * the store.  That matches the semantics a hand-rolled assignment
     * would have. */
    if (*p == '(') {
        const char * indices_start = p;
        const char * index_dup = p;
        int ndim_store = source_parse_array_indices(fe, cs, &index_dup);
        if (cs->has_error) {
            *pp = index_dup;
            return;
        }
        int ndim_load = source_parse_array_indices(fe, cs, &p);
        (void)indices_start;
        if (cs->has_error) {
            *pp = p;
            return;
        }
        if (ndim_store != ndim_load) {
            bc_set_limit_error(cs, "Internal: INC array index mismatch");
            *pp = p;
            return;
        }
        source_emit_load_array(cs, slot, vtype, is_local, ndim_load);

        source_skip_space(&p);
        uint32_t right_start = cs->code_len;
        uint8_t amount_type;
        if (*p == ',') {
            p++;
            SourceShadowMark shadow;
            source_shadow_mark(cs, p, &shadow);
            amount_type = source_parse_expression(fe, cs, &p);
            amount_type = source_shadow_value(fe, cs, &shadow, p, amount_type, amount_type);
        } else {
            bc_emit_byte(cs, OP_PUSH_ONE);
            amount_type = T_INT;
        }
        uint8_t result_type = source_emit_numeric_binary(cs, vtype, amount_type, right_start, '+');
        if (vtype == T_INT)
            source_emit_int_conversion(cs, result_type);
        else if (vtype == T_NBR)
            source_emit_float_conversion(cs, result_type);
        source_emit_store_array(cs, slot, vtype, is_local, ndim_store);
        *pp = p;
        return;
    }

    bc_emit_load_var(cs, slot, vtype, is_local);

    uint32_t right_start = cs->code_len;
    uint8_t amount_type;
    if (*p == ',') {
        p++;
        SourceShadowMark shadow;
        source_shadow_mark(cs, p, &shadow);
        amount_type = source_parse_expression(fe, cs, &p);
        amount_type = source_shadow_value(fe, cs, &shadow, p, amount_type, amount_type);
    } else {
        bc_emit_byte(cs, OP_PUSH_ONE);
        amount_type = T_INT;
    }

    uint8_t result_type = source_emit_numeric_binary(cs, vtype, amount_type, right_start, '+');
    source_emit_store_converted(cs, slot, vtype, result_type, is_local);
    *pp = p;
}

// Lightweight pre-scan — returns 1 if any parameter in the `(...)` list
// starting at `p` is declared `As <structtype>` (scalar or array).  Used
// by the SUB / FUNCTION compilers to decide whether to skip native
// compilation of the body and bridge call sites through the interpreter.
static int source_params_contain_struct(const char * p) {
    source_skip_space(&p);
    if (*p != '(') return 0;
    p++;
    while (*p && *p != ')') {
        source_skip_space(&p);
        while (isnamechar((unsigned char)*p)) p++; // name (may include dots)
        if (*p == '$' || *p == '%' || *p == '!') p++;
        source_skip_space(&p);
        if (*p == '(') { // `name()` — array param
            int d = 0;
            do {
                if (*p == '(')
                    d++;
                else if (*p == ')')
                    d--;
                else if (*p == 0)
                    return 0;
                p++;
            } while (d > 0);
            source_skip_space(&p);
        }
        // Optional `AS <type>` clause.  Only struct types trigger bridging.
        if ((p[0] == 'A' || p[0] == 'a') && (p[1] == 'S' || p[1] == 's') &&
            !isnamechar((unsigned char)p[2])) {
            p += 2;
            source_skip_space(&p);
            if (strncasecmp(p, "INTEGER", 7) != 0 &&
                strncasecmp(p, "FLOAT", 5) != 0 &&
                strncasecmp(p, "STRING", 6) != 0 &&
                isnamestart((unsigned char)*p)) {
                // A type name that's not a scalar keyword — check g_structtbl.
                if (FindStructType((unsigned char *)p) >= 0) return 1;
            }
            while (isnamechar((unsigned char)*p)) p++; // skip type name
            source_skip_space(&p);
        }
        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }
    return 0;
}

static int source_parse_params(BCCompiler * cs, const char ** pp, int sf_idx) {
    const char * p = *pp;
    int nparams = 0;
    source_skip_space(&p);
    /* MMBasic allows both `Sub foo(a, b)` and `Sub foo a, b`.  When the
     * params start with `(`, expect a matching `)`; otherwise the list
     * runs to end-of-statement. */
    int has_parens = (*p == '(');
    if (has_parens) {
        p++;
    } else if (*p == '\0' || *p == '\'' || *p == ':') {
        *pp = p;
        return 0;
    }

    while (!cs->has_error) {
        source_skip_space(&p);
        if (has_parens && *p == ')') {
            p++;
            break;
        }
        if (!has_parens && (*p == '\0' || *p == '\'' || *p == ':')) break;

        /* Optional BYVAL / BYREF prefix. Default scalar passing is by reference
         * (matching the interpreter); BYVAL forces by value. */
        int is_byval = 0;
        if (source_keyword(&p, "BYVAL")) {
            is_byval = 1;
            source_skip_space(&p);
        } else if (source_keyword(&p, "BYREF")) {
            source_skip_space(&p);
        }

        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t ptype = 0;
        if (!source_parse_varname(&p, name, &name_len, &ptype)) {
            bc_set_error(cs, "Expected parameter name");
            *pp = p;
            return nparams;
        }

        int is_array = 0;
        source_skip_space(&p);
        if (*p == '(') {
            const char * q = p + 1;
            source_skip_space(&q);
            if (*q == ')') {
                is_array = 1;
                p = q + 1;
            }
        }

        uint8_t as_type = source_parse_as_type_clause(&p);
        if (as_type != 0) ptype = as_type;
        if (ptype == 0) ptype = cs->prog_default_type;
        if (ptype == 0) {
            bc_set_error(cs, "Variable type not specified");
            *pp = p;
            return nparams;
        }

        int loc = bc_add_local(cs, name, name_len, ptype, is_array);
        if (loc >= 0 && as_type != 0) cs->locals[loc].implied = 1;
        if (nparams < BC_MAX_PARAMS) {
            cs->subfuns[sf_idx].param_types[nparams] = ptype;
            cs->subfuns[sf_idx].param_is_array[nparams] = (uint8_t)is_array;
            cs->subfuns[sf_idx].param_is_byval[nparams] = (uint8_t)is_byval;
        }
        nparams++;

        source_skip_space(&p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (has_parens) {
            if (*p == ')') {
                p++;
                break;
            }
            bc_set_error(cs, "Expected ',' or ')' in parameter list");
            break;
        }
        if (*p == '\0' || *p == '\'' || *p == ':') break;
        bc_set_error(cs, "Expected ',' in parameter list");
        break;
    }

    *pp = p;
    return nparams;
}

/* Look up an already-known variable by name (no creation). Reports its slot,
 * scope, scalar type, and whether it is an array. Returns 0 if unknown. */
static int source_lookup_known_var(BCCompiler * cs, const char * name, int name_len,
                                   uint16_t * slot_out, int * is_local_out,
                                   uint8_t * type_out, int * is_array_out) {
    if (cs->current_subfun >= 0) {
        int loc = bc_find_local(cs, name, name_len);
        if (loc >= 0) {
            if (cs->locals[loc].is_static) {
                /* STATIC names alias a persistent global slot. */
                *slot_out = cs->locals[loc].static_slot;
                *is_local_out = 0;
                *type_out = cs->slots[cs->locals[loc].static_slot].type;
                *is_array_out = cs->slots[cs->locals[loc].static_slot].is_array;
                return 1;
            }
            *slot_out = (uint16_t)loc;
            *is_local_out = 1;
            *type_out = cs->locals[loc].type;
            *is_array_out = cs->locals[loc].is_array;
            return 1;
        }
    }
    uint16_t s = bc_find_slot(cs, name, name_len);
    if (s != 0xFFFF) {
        /* CONSTs occupy slots but hold no runtime storage — never by-reference. */
        if (cs->slots[s].is_const) return 0;
        *slot_out = s;
        *is_local_out = 0;
        *type_out = cs->slots[s].type;
        *is_array_out = cs->slots[s].is_array;
        return 1;
    }
    return 0;
}

/* If the next argument is a simple scalar variable or a scalar array element
 * whose type matches a non-BYVAL parameter, emit a by-reference handle so the
 * callee's writes reach the caller's storage (matching the interpreter).
 * Returns 1 (and advances *pp) when the argument has been compiled, by
 * reference or, for a name not used before that is not a new variable of the
 * parameter's type, by value; 0 to fall back to compiling it by value. */
static int source_try_emit_ref_arg(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                   int sf_idx, int argi) {
    if (sf_idx < 0) return 0;
    BCSubFun * sf = &cs->subfuns[sf_idx];
    if (argi >= sf->nparams || argi >= BC_MAX_PARAMS) return 0;
    if (sf->param_is_byval[argi] || sf->param_is_array[argi]) return 0;
    uint8_t param_type = sf->param_types[argi];
    if (param_type == 0 || param_type == T_STRUCT) return 0;

    const char * p = *pp;
    source_skip_space(&p);
    if (!isnamestart((unsigned char)*p)) return 0;

    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t suffix = 0;
    const char * q = p;
    if (!source_parse_varname(&q, name, &name_len, &suffix)) return 0;
    if (suffix != 0 && suffix != param_type) return 0;
    source_skip_space(&q);

    if (*q == '(') {
        /* Array element: arr(i, ...). Only a known scalar-typed array, where the
         * element forms the whole argument, binds by reference. */
        uint16_t slot;
        int is_local, is_array;
        uint8_t atype;
        if (!source_lookup_known_var(cs, name, name_len, &slot, &is_local, &atype, &is_array))
            return 0;
        if (!is_array || atype != param_type) return 0;

        /* Confirm the element is the entire argument (nothing like `arr(i)+1`
         * or a struct `.field` follows) before emitting any index code. */
        const char * scan = q;
        int depth = 0;
        do {
            if (*scan == '(')
                depth++;
            else if (*scan == ')')
                depth--;
            else if (*scan == '\0')
                return 0;
            scan++;
        } while (depth > 0);
        source_skip_space(&scan);
        if (!(*scan == ',' || *scan == ')' || *scan == '\0' || *scan == '\'')) return 0;

        const char * ip = q;
        int ndim = source_parse_array_indices(fe, cs, &ip);
        if (cs->has_error || ndim == 0) return 0;
        bc_emit_byte(cs, OP_PUSHREF_AELEM);
        bc_emit_u16(cs, slot);
        bc_emit_byte(cs, (uint8_t)((is_local ? 1 : 0) | (atype == T_STR ? 2 : 0)));
        bc_emit_byte(cs, (uint8_t)ndim);
        *pp = ip;
        return 1;
    }

    /* Simple scalar variable: must be the whole argument, and a scalar of the
     * parameter's type. Anything else — a CONST, an array, a type mismatch —
     * is compiled by value. */
    if (!(*q == ',' || *q == ')' || *q == '\0' || *q == '\'')) return 0;

    uint16_t slot;
    int is_local, is_array;
    uint8_t actual_type;
    if (!source_lookup_known_var(cs, name, name_len, &slot, &is_local, &actual_type, &is_array)) {
        /* A name the program has not used yet: compiled as an expression it
         * is a new variable or something else (a function, a constant). A
         * new variable is made here and passed, as the interpreter does; its
         * load becomes the reference. */
        uint32_t start = cs->code_len;
        const char * e = p;
        (void)source_parse_expression(fe, cs, &e);
        *pp = e;
        if (cs->has_error) return 1;
        if (e != q || cs->code_len != start + 3 ||
            !source_lookup_known_var(cs, name, name_len, &slot, &is_local, &actual_type, &is_array) || is_local ||
            is_array || actual_type != param_type)
            return 1; // (compiled by value)
        uint8_t op = cs->code[start];
        uint16_t loaded;
        memcpy(&loaded, &cs->code[start + 1], 2); // (as bc_emit_u16 wrote it)
        if (loaded != slot || !(op == OP_LOAD_I || op == OP_LOAD_F || op == OP_LOAD_S)) return 1;
        source_truncate_code(cs, start);
    } else if (is_array || actual_type != param_type) {
        return 0;
    }

    bc_emit_byte(cs, is_local ? OP_PUSHREF_L : OP_PUSHREF_G);
    bc_emit_u16(cs, slot);
    bc_emit_byte(cs, param_type);
    *pp = q;
    return 1;
}

/* True if the next argument is a structure member access (`p.x`, `arr(i).x`).
 * MMBasic does not allow passing an individual member to a SUB/FUNCTION — you
 * pass the whole structure, or copy member data out with STRUCT EXTRACT — so
 * the interpreter rejects it. (Whole-struct / struct-element arguments go to
 * struct-typed parameters, whose calls are bridged and never reach here.) */
static int source_arg_is_struct_member(BCCompiler * cs, const char * p) {
    source_skip_space(&p);
    if (!isnamestart((unsigned char)*p)) return 0;
    char name[MAXVARLEN + 1];
    int nl = 0;
    uint8_t suf = 0;
    if (!source_parse_varname(&p, name, &nl, &suf)) return 0;

    /* source_parse_varname may fold a `.member` tail into name. */
    const char * dot = memchr(name, '.', (size_t)nl);
    int baselen = dot ? (int)(dot - name) : (suf ? nl - 1 : nl);
    if (baselen <= 0) return 0;

    int is_struct = 0;
    uint16_t slot = bc_find_slot_any_type(cs, name, baselen);
    if (slot != 0xFFFF && cs->slots[slot].type == T_STRUCT) is_struct = 1;
    if (!is_struct && cs->current_subfun >= 0) {
        int loc = bc_find_local_any_type(cs, name, baselen);
        if (loc >= 0 && cs->locals[loc].type == T_STRUCT) is_struct = 1;
    }
    if (!is_struct) return 0;
    if (dot) return 1;

    /* Member access may follow an array subscript: `arr(i).member`. */
    source_skip_space(&p);
    if (*p == '(') {
        int d = 0;
        do {
            if (*p == '(')
                d++;
            else if (*p == ')')
                d--;
            else if (*p == '\0')
                return 0;
            p++;
        } while (d > 0);
        source_skip_space(&p);
    }
    return (*p == '.');
}

static int source_compile_call_args(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                    int require_parens, int sf_idx) {
    const char * p = *pp;
    int nargs = 0;
    uint32_t args_start = cs->code_len;
    source_skip_space(&p);

    int has_parens = (*p == '(');
    if (has_parens)
        p++;
    else if (require_parens) {
        bc_set_error(cs, "Expected '(' in function call");
        *pp = p;
        return 0;
    } else if (*p == '\0' || *p == '\'') {
        *pp = p;
        return 0;
    }

    while (!cs->has_error) {
        source_skip_space(&p);
        if (has_parens && *p == ')') {
            p++;
            break;
        }
        if (!has_parens && (*p == '\0' || *p == '\'')) break;

        if (source_arg_is_struct_member(cs, p)) {
            bc_set_error(cs, "Cannot pass a structure member as an argument");
            break;
        }
        if (!source_try_emit_ref_arg(fe, cs, &p, sf_idx, nargs)) {
            (void)source_parse_expression(fe, cs, &p);
            if (cs->has_error) break;
        }
        nargs++;

        source_skip_space(&p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (has_parens) {
            if (*p == ')') {
                p++;
                break;
            }
            bc_set_error(cs, "Expected ',' or ')' in argument list");
        }
        break;
    }

    /* More arguments than parameters: the interpreter raises the error when
     * the call runs, before it evaluates any of them. */
    if (!cs->has_error && sf_idx >= 0 && nargs > cs->subfuns[sf_idx].nparams) {
        source_truncate_code(cs, args_start);
        const char * msg = "Argument list";
        uint16_t midx = bc_add_constant_string(cs, (const uint8_t *)msg, (int)strlen(msg));
        bc_emit_byte(cs, OP_PUSH_STR);
        bc_emit_u16(cs, midx);
        bc_emit_byte(cs, OP_ERROR_S);
        nargs = 0;
    }

    *pp = p;
    return nargs;
}

/* An optional `LENGTH n` in a LOCAL: emits n as an integer, returns 1 if found. */
static int source_compile_local_length(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * q = *pp;
    source_skip_space(&q);
    if (!source_keyword(&q, "LENGTH")) return 0;
    /* below comparisons, so `LENGTH 2 = "xy"` leaves the initialiser */
    uint8_t type = source_parse_shift_expr(fe, cs, &q);
    source_emit_int_conversion(cs, type);
    *pp = q;
    return 1;
}

static void source_compile_local(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    if (cs->current_subfun < 0) {
        bc_set_error(cs, "LOCAL outside SUB/FUNCTION");
        *pp = p;
        return;
    }

    uint8_t forced_type = 0;
    source_skip_space(&p);
    if (strncasecmp(p, "INTEGER", 7) == 0 && !isnamechar((unsigned char)p[7])) {
        forced_type = T_INT;
        p += 7;
    } else if (strncasecmp(p, "FLOAT", 5) == 0 && !isnamechar((unsigned char)p[5])) {
        forced_type = T_NBR;
        p += 5;
    } else if (strncasecmp(p, "STRING", 6) == 0 && !isnamechar((unsigned char)p[6])) {
        forced_type = T_STR;
        p += 6;
    }

    while (!cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t vtype = 0;
        if (!source_parse_varname(&p, name, &name_len, &vtype)) {
            bc_set_error(cs, "Expected name in LOCAL");
            *pp = p;
            return;
        }

        int is_array = 0;
        int arr_ndim = 0;
        source_skip_space(&p);
        if (*p == '(') {
            p++;
            source_skip_space(&p);
            if (*p == ')') {
                /* Empty () — an array received as a parameter, no allocation. */
                is_array = 1;
                p++;
            } else {
                /* Sized local array `b(n[,n...])` — emit the dimension
                 * expressions now; the OP_DIM_LOCAL_ARR below pops them. */
                is_array = 1;
                while (!cs->has_error) {
                    uint8_t dtype = source_parse_expression(fe, cs, &p);
                    source_emit_int_conversion(cs, dtype);
                    arr_ndim++;
                    source_skip_space(&p);
                    if (*p != ',') break;
                    p++;
                }
                if (*p != ')') {
                    bc_set_error(cs, "Expected ')' in LOCAL");
                    *pp = p;
                    return;
                }
                p++;
            }
        }

        /* LENGTH n, before or after the AS clause: the length is pushed
         * above any dimensions and OP_LOCAL_LENGTH takes it before the
         * array is allocated. */
        int has_length = source_compile_local_length(fe, cs, &p);
        uint8_t as_type = source_parse_as_type_clause(&p);
        if (!has_length) has_length = source_compile_local_length(fe, cs, &p);
        if (as_type != 0) vtype = as_type;
        int implied = as_type != 0 || forced_type != 0;
        if (vtype == 0) vtype = forced_type ? forced_type : bc_default_type(cs);
        if (vtype == 0) {
            bc_set_error(cs, "Variable type not specified"); // (OPTION DEFAULT NONE)
            *pp = p;
            return;
        }
        if (has_length && vtype != T_STR) {
            bc_set_error(cs, "Unexpected text: LENGTH");
            *pp = p;
            return;
        }
        int local_idx = bc_add_local(cs, name, name_len, vtype, is_array);
        if (local_idx >= 0) cs->locals[local_idx].implied = (uint8_t)implied;
        if (has_length && local_idx >= 0) {
            bc_emit_byte(cs, OP_LOCAL_LENGTH);
            bc_emit_u16(cs, (uint16_t)local_idx);
        }

        if (is_array && arr_ndim > 0 && local_idx >= 0) {
            uint8_t dim_op = (vtype == T_INT)   ? OP_DIM_LOCAL_ARR_I
                             : (vtype == T_STR) ? OP_DIM_LOCAL_ARR_S
                                                : OP_DIM_LOCAL_ARR_F;
            bc_emit_byte(cs, dim_op);
            bc_emit_u16(cs, (uint16_t)local_idx);
            bc_emit_byte(cs, (uint8_t)arr_ndim);
        }

        /* Optional `= expr` initialiser. The interpreter accepts
         * `LOCAL INTEGER x = 5` so the VM compiler must too. Mirrors
         * source_compile_dim's `=` handling but stores into the local
         * slot just allocated, not a global. */
        source_skip_space(&p);
        if (is_array && arr_ndim > 0 && local_idx >= 0 && *p == '=') {
            if (!source_compile_array_init(fe, cs, &p, (uint16_t)local_idx, 1, vtype)) {
                *pp = p;
                return;
            }
        } else if (!is_array && local_idx >= 0 && *p == '=') {
            p++;
            uint8_t etype = source_parse_expression(fe, cs, &p);
            if ((vtype & T_STR) && !(etype & T_STR)) {
                bc_set_error(cs, "Cannot assign numeric expression to string variable");
                *pp = p;
                return;
            }
            if (!(vtype & T_STR) && (etype & T_STR)) {
                bc_set_error(cs, "Cannot assign string expression to numeric variable");
                *pp = p;
                return;
            }
            source_emit_store_converted(cs, (uint16_t)local_idx, vtype, etype, 1);
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    *pp = p;
}

/* Does a STATIC item, from just after its name, carry a LENGTH or an
 * initialiser before the comma that ends it? */
static int source_static_item_has_setup(const char * p) {
    int depth = 0, in_str = 0;
    for (; *p && *p != '\n'; p++) {
        if (*p == '"') {
            in_str = !in_str;
            continue;
        }
        if (in_str) continue;
        if (*p == '\'') return 0;
        if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
        } else if (depth == 0) {
            if (*p == ',' || *p == ':') return 0;
            if (*p == '=') return 1;
            if (strncasecmp(p, "LENGTH", 6) == 0 && !isnamechar((unsigned char)p[-1]) &&
                !isnamechar((unsigned char)p[6]))
                return 1;
        }
    }
    return 0;
}

/* STATIC declares function-scoped variables that persist across calls. Each is
 * a global slot named SUBNAME.VAR, as the interpreter names it, aliased to the
 * plain name for the rest of the function. As in the interpreter, an array's
 * dimensions, a LENGTH and an initialiser are evaluated on the first call only,
 * guarded by a hidden flag. */
static void source_compile_static(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    if (cs->current_subfun < 0) {
        bc_set_error(cs, "STATIC outside SUB/FUNCTION");
        *pp = p;
        return;
    }

    uint8_t forced_type = 0;
    source_skip_space(&p);
    if (strncasecmp(p, "INTEGER", 7) == 0 && !isnamechar((unsigned char)p[7])) {
        forced_type = T_INT;
        p += 7;
    } else if (strncasecmp(p, "FLOAT", 5) == 0 && !isnamechar((unsigned char)p[5])) {
        forced_type = T_NBR;
        p += 5;
    } else if (strncasecmp(p, "STRING", 6) == 0 && !isnamechar((unsigned char)p[6])) {
        forced_type = T_STR;
        p += 6;
    }

    while (!cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t vtype = 0;
        if (!source_parse_varname(&p, name, &name_len, &vtype)) {
            bc_set_error(cs, "Expected name in STATIC");
            *pp = p;
            return;
        }
        /* the interpreter keeps a STATIC as SUBNAME.VAR, so the two names
         * come to at most 31 characters together */
        if (cs->current_subfun >= 0 &&
            (int)strlen(cs->subfuns[cs->current_subfun].name) + name_len - (vtype ? 1 : 0) > MAXVARLEN - 1) {
            bc_set_error(cs, "Variable name too long");
            *pp = p;
            return;
        }

        source_skip_space(&p);
        int is_array = (*p == '(');
        uint16_t guard = 0xFFFF;
        uint32_t skip = 0;
        if (is_array || source_static_item_has_setup(p)) {
            guard = source_alloc_hidden_slot(cs, T_INT);
            bc_emit_load_var(cs, guard, T_INT, 0);
            skip = source_emit_jmp_placeholder(cs, OP_JNZ);
        }

        int ndim = 0;
        if (is_array) {
            p++;
            source_skip_space(&p);
            if (*p == ')') {
                bc_set_error(cs, "Array dimensions");
                *pp = p;
                return;
            }
            while (!cs->has_error) {
                uint8_t dtype = source_parse_expression(fe, cs, &p);
                source_emit_int_conversion(cs, dtype);
                ndim++;
                source_skip_space(&p);
                if (*p != ',') break;
                p++;
            }
            if (*p != ')') {
                bc_set_error(cs, "Expected ')' in STATIC");
                *pp = p;
                return;
            }
            p++;
        }

        /* LENGTH n, before or after the AS clause, as in LOCAL */
        int has_length = source_compile_local_length(fe, cs, &p);
        uint8_t as_type = source_parse_as_type_clause(&p);
        if (!has_length) has_length = source_compile_local_length(fe, cs, &p);
        if (as_type != 0) vtype = as_type;
        int implied = as_type != 0 || forced_type != 0;
        if (vtype == 0) vtype = forced_type ? forced_type : bc_default_type(cs);
        if (vtype == 0) {
            bc_set_error(cs, "Variable type not specified"); // (OPTION DEFAULT NONE)
            *pp = p;
            return;
        }
        if (has_length && vtype != T_STR) {
            bc_set_error(cs, "Unexpected text: LENGTH");
            *pp = p;
            return;
        }

        char sname[MAXVARLEN + 1];
        int slen = bc_static_slot_name(cs->subfuns[cs->current_subfun].name, name, sname);
        uint16_t gslot = source_resolve_global(cs, sname, slen, vtype, 1);
        if (gslot == 0xFFFF) {
            *pp = p;
            return;
        }
        if (is_array) bc_slot_make_array(cs, gslot);
        cs->slots[gslot].implied = (uint8_t)implied;
        if (has_length) {
            bc_emit_byte(cs, OP_GLOBAL_LENGTH);
            bc_emit_u16(cs, gslot);
        }
        if (is_array) {
            uint8_t dim_op = (vtype == T_INT) ? OP_DIM_ARR_I : (vtype == T_STR) ? OP_DIM_ARR_S
                                                                                : OP_DIM_ARR_F;
            bc_emit_byte(cs, dim_op);
            bc_emit_u16(cs, gslot);
            bc_emit_byte(cs, (uint8_t)ndim);
        }

        int loc = bc_add_local(cs, name, name_len, vtype, is_array);
        if (loc >= 0) {
            cs->locals[loc].is_static = 1;
            cs->locals[loc].static_slot = gslot;
            cs->locals[loc].implied = (uint8_t)implied;
        }

        source_skip_space(&p);
        if (*p == '=' && is_array) {
            if (!source_compile_array_init(fe, cs, &p, gslot, 0, vtype)) {
                *pp = p;
                return;
            }
        } else if (*p == '=') {
            p++;
            uint8_t etype = source_parse_expression(fe, cs, &p);
            if ((vtype & T_STR) && !(etype & T_STR)) {
                bc_set_error(cs, "Cannot assign numeric expression to string variable");
                *pp = p;
                return;
            }
            if (!(vtype & T_STR) && (etype & T_STR)) {
                bc_set_error(cs, "Cannot assign string expression to numeric variable");
                *pp = p;
                return;
            }
            source_emit_store_converted(cs, gslot, vtype, etype, 0);
        }
        if (guard != 0xFFFF) {
            bc_emit_byte(cs, OP_PUSH_ONE);
            bc_emit_store_var(cs, guard, T_INT, 0);
            source_patch_jmp_here(cs, skip);
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    *pp = p;
}

static void source_compile_sub(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    const char * name_start = p;
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t unused_type = 0;
    if (!source_parse_varname(&p, name, &name_len, &unused_type)) {
        bc_set_error(cs, "Expected SUB name");
        *pp = p;
        return;
    }
    if (unused_type != 0) {
        bc_set_error(cs, "SUB name cannot have a type suffix");
        *pp = p;
        return;
    }

    /* Phase 7/8: if any parameter is `As <struct>`, or the predeclare body
     * scan already flagged this SUB as bridged (Phase 8: body contains
     * `LOCAL … AS <struct>`), skip body compilation and let the interpreter
     * own the sub.  The predeclare pass populates cs->subfuns[] before the
     * main compile pass runs, so .bridged is reliable here. */
    int predecl_idx = bc_find_subfun(cs, name_start, name_len);
    int predecl_bridged = (predecl_idx >= 0 && cs->subfuns[predecl_idx].bridged);
    if (predecl_bridged || source_params_contain_struct(p)) {
        fe->in_struct_fn = 1;
        if (predecl_idx >= 0) cs->subfuns[predecl_idx].bridged = 1;
        source_skip_space(&p);
        if (*p == '(') {
            int d = 0;
            do {
                if (*p == '(')
                    d++;
                else if (*p == ')')
                    d--;
                else if (*p == 0)
                    break;
                p++;
            } while (d > 0);
        }
        *pp = p;
        return;
    }

    int sf_idx = source_get_or_create_subfun(cs, name_start, name_len, 0);
    if (sf_idx < 0) {
        *pp = p;
        return;
    }

    uint32_t skip_patch = source_emit_jmp_placeholder(cs, OP_JMP);
    cs->subfuns[sf_idx].entry_addr = cs->code_len;
    cs->subfuns[sf_idx].line = (uint16_t)cs->current_line;
    cs->current_subfun = sf_idx;
    cs->sub_first_label = UINT32_MAX;
    cs->local_count = 0;

    cs->subfuns[sf_idx].nparams = (uint8_t)source_parse_params(cs, &p, sf_idx);

    bc_emit_byte(cs, OP_ENTER_FRAME);
    uint32_t nlocals_patch = cs->code_len;
    bc_emit_u16(cs, 0);

    bc_nest_push(cs, NEST_SUB);
    BCNestEntry * ne = bc_nest_top(cs);
    if (ne) {
        ne->addr1 = skip_patch;
        ne->addr2 = nlocals_patch;
    }
    *pp = p;
}

static void source_compile_end_sub(BCCompiler * cs) {
    BCNestEntry * ne = bc_nest_top(cs);
    if (!ne || ne->type != NEST_SUB) {
        bc_set_error(cs, "END SUB without matching SUB");
        return;
    }
    bc_patch_u16(cs, ne->addr2, cs->local_count);
    if (cs->current_subfun >= 0) {
        cs->subfuns[cs->current_subfun].nlocals = cs->local_count;
        bc_commit_locals(cs, cs->current_subfun);
    }
    bc_emit_byte(cs, OP_LEAVE_FRAME);
    bc_emit_byte(cs, OP_RET_SUB);
    source_patch_jmp_here(cs, ne->addr1);
    cs->current_subfun = -1;
    cs->local_count = 0;
    bc_nest_pop(cs);
}

static void source_compile_function(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    const char * name_start = p;
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t ret_type = 0;
    if (!source_parse_varname(&p, name, &name_len, &ret_type)) {
        bc_set_error(cs, "Expected FUNCTION name");
        *pp = p;
        return;
    }
    int has_suffix = (ret_type != 0);
    int sf_name_len = has_suffix ? name_len - 1 : name_len;
    if (ret_type == 0) ret_type = cs->prog_default_type ? cs->prog_default_type : T_NBR;

    /* Peek at the param list + `AS <type>` clause WITHOUT committing.  If
     * either the return type or any parameter is `AS <struct>`, skip body
     * compilation — the interpreter owns the function and call sites
     * bridge (struct-return goes through source_lhs_is_whole_struct;
     * struct-param subs/fns drop through to the statement-bridge). */
    {
        int has_struct_param = source_params_contain_struct(p);
        const char * peek = p;
        source_skip_space(&peek);
        if (*peek == '(') {
            int d = 0;
            do {
                if (*peek == '(')
                    d++;
                else if (*peek == ')')
                    d--;
                else if (*peek == 0)
                    break;
                peek++;
            } while (d > 0);
        }
        int sidx = -1;
        uint8_t peek_type = source_parse_as_type_clause_ex(&peek, &sidx);
        int predecl_idx = bc_find_subfun(cs, name_start, sf_name_len);
        int predecl_bridged = (predecl_idx >= 0 && cs->subfuns[predecl_idx].bridged);
        if (predecl_bridged || has_struct_param || peek_type == T_STRUCT) {
            fe->in_struct_fn = 1;
            if (predecl_idx >= 0) cs->subfuns[predecl_idx].bridged = 1;
            p = peek;
            *pp = p;
            return;
        }
    }

    int sf_idx = source_get_or_create_subfun(cs, name_start, sf_name_len, ret_type);
    if (sf_idx < 0) {
        *pp = p;
        return;
    }

    uint32_t skip_patch = source_emit_jmp_placeholder(cs, OP_JMP);
    cs->subfuns[sf_idx].entry_addr = cs->code_len;
    cs->subfuns[sf_idx].line = (uint16_t)cs->current_line;
    cs->current_subfun = sf_idx;
    cs->sub_first_label = UINT32_MAX;
    cs->local_count = 0;

    bc_add_local(cs, name_start, has_suffix ? name_len : sf_name_len, ret_type, 0);
    cs->subfuns[sf_idx].nparams = (uint8_t)source_parse_params(cs, &p, sf_idx);
    uint8_t as_type = source_parse_as_type_clause(&p);
    if (as_type != 0 && !has_suffix) {
        ret_type = as_type;
        cs->subfuns[sf_idx].return_type = ret_type;
        cs->locals[0].type = ret_type;
        cs->locals[0].implied = 1;
    } else if (!has_suffix && cs->prog_default_type == 0) {
        bc_set_error(cs, "Variable type not specified"); // (OPTION DEFAULT NONE)
    }

    bc_emit_byte(cs, OP_ENTER_FRAME);
    uint32_t nlocals_patch = cs->code_len;
    bc_emit_u16(cs, 0);

    bc_nest_push(cs, NEST_FUNCTION);
    BCNestEntry * ne = bc_nest_top(cs);
    if (ne) {
        ne->addr1 = skip_patch;
        ne->addr2 = nlocals_patch;
        ne->var_slot = 0;
        ne->var_type = ret_type;
    }
    *pp = p;
}

static void source_compile_end_function(BCCompiler * cs) {
    BCNestEntry * ne = bc_nest_top(cs);
    if (!ne || ne->type != NEST_FUNCTION) {
        bc_set_error(cs, "END FUNCTION without matching FUNCTION");
        return;
    }
    bc_patch_u16(cs, ne->addr2, cs->local_count);
    if (cs->current_subfun >= 0) {
        cs->subfuns[cs->current_subfun].nlocals = cs->local_count;
        bc_commit_locals(cs, cs->current_subfun);
    }
    bc_emit_load_var(cs, ne->var_slot, ne->var_type, 1);
    bc_emit_byte(cs, OP_LEAVE_FRAME);
    bc_emit_byte(cs, OP_RET_FUN);
    source_patch_jmp_here(cs, ne->addr1);
    cs->current_subfun = -1;
    cs->local_count = 0;
    bc_nest_pop(cs);
}

/* ======================================================================
 * '!FAST loop converter — stack bytecode to register micro-ops
 * ====================================================================== */

#ifndef BC_FAST_MAX_ROP_BYTES
#define BC_FAST_MAX_ROP_BYTES 4096
#endif

#ifndef BC_FAST_MAX_BC_BYTES
#define BC_FAST_MAX_BC_BYTES 4096
#endif

/* Converter state */
typedef struct {
    uint8_t rop[BC_FAST_MAX_ROP_BYTES]; /* micro-op output buffer */
    uint32_t rop_len;
    int rop_overflow;

    /* Simulated stack — each entry is a register index */
    uint8_t sim[64];
    int sim_sp;

    /* Register allocation */
    int nlocals; /* regs 0..nlocals-1 = local frame slots */

    /* Global register map */
    struct {
        uint16_t slot;
    } globals[32];
    int nglobals;

    /* Constant register map */
    struct {
        int64_t ival;
        double fval;
        uint8_t type;
    } consts[32];
    int nconsts;

    /* Array reference map (for 1D array access in fast loop) */
    struct {
        uint8_t is_local;
        uint16_t slot;
    } arrays[16];
    int narrays;

    int temp_base; /* first temp register index */
    int temp_next; /* next available temp */
    int max_regs;  /* high-water mark */

    /* Bytecode-to-ROP offset mapping (for jump resolution) */
    uint16_t bc_to_rop[BC_FAST_MAX_BC_BYTES + 1]; /* indexed by bc offset within loop */
    uint32_t bc_len;                              /* length of loop bytecode being converted */

    /* Forward jump fixups */
    struct {
        uint32_t rop_addr;
        uint32_t bc_target;
    } fixups[64];
    int fixup_count;

    /* Last line number seen (for error reporting) */
    uint16_t last_line;
} FastConv;

static void fc_emit(FastConv * fc, uint8_t b) {
    if (fc->rop_len < sizeof(fc->rop))
        fc->rop[fc->rop_len++] = b;
    else
        fc->rop_overflow = 1;
}

static void fc_emit_u16(FastConv * fc, uint16_t v) {
    fc_emit(fc, v & 0xFF);
    fc_emit(fc, (v >> 8) & 0xFF);
}

static void fc_emit_i16(FastConv * fc, int16_t v) {
    fc_emit_u16(fc, (uint16_t)v);
}

/* Push a register index onto the simulated stack */
static void fc_sim_push(FastConv * fc, uint8_t reg) {
    if (fc->sim_sp < 63) fc->sim[++fc->sim_sp] = reg;
}

static uint8_t fc_sim_pop(FastConv * fc) {
    return (fc->sim_sp >= 0) ? fc->sim[fc->sim_sp--] : 0;
}

/* Allocate a temporary register */
static uint8_t fc_alloc_temp(FastConv * fc) {
    uint8_t r = (uint8_t)fc->temp_next++;
    if (fc->temp_next > fc->max_regs) fc->max_regs = fc->temp_next;
    return r;
}

/* Reset temp allocator at statement boundary */
static void fc_reset_temps(FastConv * fc) {
    fc->temp_next = fc->temp_base;
}

/* Find or create a global register mapping */
static uint8_t fc_global_reg(FastConv * fc, uint16_t slot) {
    for (int i = 0; i < fc->nglobals; i++) {
        if (fc->globals[i].slot == slot)
            return (uint8_t)(fc->nlocals + i);
    }
    if (fc->nglobals >= 32) return 0; /* overflow — should error */
    int idx = fc->nglobals++;
    fc->globals[idx].slot = slot;
    /* Adjust temp_base and temp_next */
    fc->temp_base = fc->nlocals + fc->nglobals + fc->nconsts;
    fc->temp_next = fc->temp_base;
    return (uint8_t)(fc->nlocals + idx);
}

/* Find or create a constant register mapping */
static uint8_t fc_const_reg_i(FastConv * fc, int64_t val) {
    int base = fc->nlocals + fc->nglobals;
    for (int i = 0; i < fc->nconsts; i++) {
        if (fc->consts[i].type == T_INT && fc->consts[i].ival == val)
            return (uint8_t)(base + i);
    }
    if (fc->nconsts >= 32) return 0;
    int idx = fc->nconsts++;
    fc->consts[idx].type = T_INT;
    fc->consts[idx].ival = val;
    fc->temp_base = fc->nlocals + fc->nglobals + fc->nconsts;
    fc->temp_next = fc->temp_base;
    return (uint8_t)(base + idx);
}

static uint8_t fc_const_reg_f(FastConv * fc, double val) {
    int base = fc->nlocals + fc->nglobals;
    for (int i = 0; i < fc->nconsts; i++) {
        if (fc->consts[i].type == T_NBR) {
            double d;
            memcpy(&d, &fc->consts[i].fval, sizeof(d));
            if (d == val) return (uint8_t)(base + i);
        }
    }
    if (fc->nconsts >= 32) return 0;
    int idx = fc->nconsts++;
    fc->consts[idx].type = T_NBR;
    fc->consts[idx].fval = val;
    fc->temp_base = fc->nlocals + fc->nglobals + fc->nconsts;
    fc->temp_next = fc->temp_base;
    return (uint8_t)(base + idx);
}

/* Find or create an array reference */
static uint8_t fc_array_ref(FastConv * fc, uint8_t is_local, uint16_t slot) {
    for (int i = 0; i < fc->narrays; i++) {
        if (fc->arrays[i].is_local == is_local && fc->arrays[i].slot == slot)
            return (uint8_t)i;
    }
    if (fc->narrays >= 16) return 0;
    int idx = fc->narrays++;
    fc->arrays[idx].is_local = is_local;
    fc->arrays[idx].slot = slot;
    return (uint8_t)idx;
}

/* Emit a 3-register op: [op][dst][s1][s2] */
static void fc_emit_3reg(FastConv * fc, uint8_t op, uint8_t dst, uint8_t s1, uint8_t s2) {
    fc_emit(fc, op);
    fc_emit(fc, dst);
    fc_emit(fc, s1);
    fc_emit(fc, s2);
}

/* Emit a 2-register op: [op][dst][src] */
static void fc_emit_2reg(FastConv * fc, uint8_t op, uint8_t dst, uint8_t src) {
    fc_emit(fc, op);
    fc_emit(fc, dst);
    fc_emit(fc, src);
}

/* Try to patch the previous micro-op's destination to avoid a MOV.
 * Returns 1 if successful. */
static int fc_patch_prev_dst(FastConv * fc, uint8_t old_dst, uint8_t new_dst) {
    if (fc->rop_len < 3) return 0;
    /* For 4-byte ops (3-reg): dst is at [-3] */
    if (fc->rop_len >= 4) {
        uint8_t op4 = fc->rop[fc->rop_len - 4];
        /* Check if it's a 4-byte arithmetic/comparison op */
        if ((op4 >= ROP_ADD_I && op4 <= ROP_DIV_F) ||
            (op4 >= ROP_AND && op4 <= ROP_SHR) ||
            (op4 >= ROP_EQ_I && op4 <= ROP_GE_I) ||
            op4 == ROP_SQRDIV ||
            op4 == ROP_SQRSHR) {
            if (fc->rop[fc->rop_len - 3] == old_dst) {
                fc->rop[fc->rop_len - 3] = new_dst;
                return 1;
            }
        }
    }
    /* 5-byte ops (MULSHR): dst at [-4] */
    if (fc->rop_len >= 5) {
        uint8_t op5 = fc->rop[fc->rop_len - 5];
        if (op5 == ROP_MULDIV || op5 == ROP_MULSHR) {
            if (fc->rop[fc->rop_len - 4] == old_dst) {
                fc->rop[fc->rop_len - 4] = new_dst;
                return 1;
            }
        }
    }
    /* 6-byte ops (MULSHRADD): dst at [-5] */
    if (fc->rop_len >= 6) {
        uint8_t op6 = fc->rop[fc->rop_len - 6];
        if (op6 == ROP_MULSHRADD) {
            if (fc->rop[fc->rop_len - 5] == old_dst) {
                fc->rop[fc->rop_len - 5] = new_dst;
                return 1;
            }
        }
    }
    /* 3-byte ops (unary/mov/cvt): dst at [-2] */
    if (fc->rop_len >= 3) {
        uint8_t op3 = fc->rop[fc->rop_len - 3];
        if ((op3 >= ROP_NEG_I && op3 <= ROP_INV) ||
            op3 == ROP_MOV || op3 == ROP_CVT_I2F || op3 == ROP_CVT_F2I) {
            if (fc->rop[fc->rop_len - 2] == old_dst) {
                fc->rop[fc->rop_len - 2] = new_dst;
                return 1;
            }
        }
    }
    return 0;
}

/* Record a forward jump fixup */
static void fc_add_fixup(FastConv * fc, uint32_t rop_addr, uint32_t bc_target) {
    if (fc->fixup_count < 64) {
        fc->fixups[fc->fixup_count].rop_addr = rop_addr;
        fc->fixups[fc->fixup_count].bc_target = bc_target;
        fc->fixup_count++;
    }
}

/*
 * Convert loop bytecode [loop_start, loop_end) to register micro-ops.
 * Returns 1 on success, 0 on failure (sets cs->error_msg).
 */
static int source_convert_fast_loop(BCCompiler * cs, uint32_t loop_start,
                                    uint32_t loop_end) {
    /* Heap-allocate: FastConv is ~12KB, too large for the 4KB device stack */
    FastConv * fcp = (FastConv *)BC_COMPILER_ALLOC(sizeof(FastConv));
    if (!fcp) {
#if defined(BC_FAST_OOM_SOFT) && BC_FAST_OOM_SOFT
        return 1;
#else
        bc_set_limit_error(cs, "'!FAST: out of memory");
        return 0;
#endif
    }
    memset(fcp, 0, sizeof(*fcp));
#define fc (*fcp)
    fc.sim_sp = -1;
    fc.nlocals = (cs->current_subfun >= 0) ? cs->local_count : 0;
    fc.temp_base = fc.nlocals;
    fc.temp_next = fc.temp_base;
    fc.max_regs = fc.nlocals;
    fc.bc_len = loop_end - loop_start;

    int fc_result = 0; /* used by FC_FAIL */
#define FC_FAIL          \
    do {                 \
        fc_result = 0;   \
        goto fc_cleanup; \
    } while (0)
#define FC_OK            \
    do {                 \
        fc_result = 1;   \
        goto fc_cleanup; \
    } while (0)

    if (fc.bc_len > BC_FAST_MAX_BC_BYTES) {
        bc_set_error(cs, "'!FAST loop too large");
        FC_FAIL;
    }

    /* Initialize bc_to_rop mapping with sentinel values */
    memset(fc.bc_to_rop, 0xFF, sizeof(fc.bc_to_rop));

    uint8_t * base = &cs->code[loop_start];
    uint8_t * end = &cs->code[loop_end];

    /* Fast loops only work inside subs/functions (locals only).
     * Module-scope globals have a register allocation collision with constants. */
    if (fc.nlocals == 0) {
        bc_set_error(cs, "'!FAST requires loop to be inside a SUB or FUNCTION");
        FC_FAIL;
    }

    /* Pre-scan: register all constants so temp registers never overlap with them.
     * Without this, temps allocated before a constant is first seen can collide. */
    {
        uint8_t * scan = base;
        while (scan < end) {
            uint8_t sop = *scan++;
            switch (sop) {
            case OP_PUSH_INT: {
                int64_t v;
                memcpy(&v, scan, 8);
                scan += 8;
                fc_const_reg_i(&fc, v);
                break;
            }
            case OP_PUSH_FLT: {
                double v;
                memcpy(&v, scan, 8);
                scan += 8;
                fc_const_reg_f(&fc, v);
                break;
            }
            case OP_PUSH_ZERO:
                fc_const_reg_i(&fc, 0);
                break;
            case OP_PUSH_ONE:
                fc_const_reg_i(&fc, 1);
                break;
            /* Skip operand bytes for known opcodes */
            case OP_LOAD_LOCAL_I:
            case OP_LOAD_LOCAL_F:
            case OP_LOAD_LOCAL_S:
            case OP_STORE_LOCAL_I:
            case OP_STORE_LOCAL_F:
            case OP_STORE_LOCAL_S:
            case OP_LOAD_I:
            case OP_LOAD_F:
            case OP_LOAD_S:
            case OP_STORE_I:
            case OP_STORE_F:
            case OP_STORE_S:
            case OP_INC_I:
            case OP_LINE:
            case OP_STMT:
                scan += 2;
                break;
            case OP_LINE_N:
                scan += 4;
                break;
            case OP_STMT_COUNT:
                break;
            case OP_LOAD_ARR_I:
            case OP_LOAD_ARR_F:
            case OP_LOAD_ARR_S:
            case OP_STORE_ARR_I:
            case OP_STORE_ARR_F:
            case OP_STORE_ARR_S:
                scan += 3;
                break; /* slot:16 + ndim:8 */
            case OP_JMP:
            case OP_JZ:
            case OP_JNZ:
                scan += 2;
                break;
            case OP_JCMP_I:
            case OP_JCMP_F:
                scan += 3;
                break; /* rel:8 + off:16 */
            case OP_MOV_VAR:
                scan += 5;
                break; /* kind:8 src:16 dst:16 */
            default:
                break; /* zero-operand opcodes (arithmetic, etc) */
            }
        }
    }

    uint8_t * pc = base;

    while (pc < end) {
        uint32_t bc_off = (uint32_t)(pc - base);
        fc.bc_to_rop[bc_off] = (uint16_t)fc.rop_len;

        uint8_t op = *pc++;
        switch (op) {

        /* --- Loads --- */
        case OP_LOAD_LOCAL_I:
        case OP_LOAD_LOCAL_F: {
            uint16_t off;
            memcpy(&off, pc, 2);
            pc += 2;
            fc_sim_push(&fc, (uint8_t)off);
            break;
        }
        case OP_LOAD_I:
        case OP_LOAD_F: {
            uint16_t slot;
            memcpy(&slot, pc, 2);
            pc += 2;
            uint8_t r = fc_global_reg(&fc, slot);
            fc_sim_push(&fc, r);
            break;
        }

        /* --- Stores --- */
        case OP_STORE_LOCAL_I:
        case OP_STORE_LOCAL_F: {
            uint16_t off;
            memcpy(&off, pc, 2);
            pc += 2;
            uint8_t src = fc_sim_pop(&fc);
            if (src != (uint8_t)off) {
                if (!fc_patch_prev_dst(&fc, src, (uint8_t)off))
                    fc_emit_2reg(&fc, ROP_MOV, (uint8_t)off, src);
            }
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }
        case OP_STORE_I:
        case OP_STORE_F: {
            uint16_t slot;
            memcpy(&slot, pc, 2);
            pc += 2;
            uint8_t dst = fc_global_reg(&fc, slot);
            uint8_t src = fc_sim_pop(&fc);
            if (src != dst) {
                if (!fc_patch_prev_dst(&fc, src, dst))
                    fc_emit_2reg(&fc, ROP_MOV, dst, src);
            }
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }

        /* --- Constants --- */
        case OP_PUSH_INT: {
            int64_t val;
            memcpy(&val, pc, 8);
            pc += 8;
            uint8_t r = fc_const_reg_i(&fc, val);
            fc_sim_push(&fc, r);
            break;
        }
        case OP_PUSH_FLT: {
            double val;
            memcpy(&val, pc, 8);
            pc += 8;
            uint8_t r = fc_const_reg_f(&fc, val);
            fc_sim_push(&fc, r);
            break;
        }
        case OP_PUSH_ZERO: {
            uint8_t r = fc_const_reg_i(&fc, 0);
            fc_sim_push(&fc, r);
            break;
        }
        case OP_PUSH_ONE: {
            uint8_t r = fc_const_reg_i(&fc, 1);
            fc_sim_push(&fc, r);
            break;
        }

        /* --- Integer binary arithmetic --- */
        case OP_ADD_I:
        case OP_SUB_I:
        case OP_MUL_I:
        case OP_IDIV_I:
        case OP_MOD_I: {
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            uint8_t rop;
            switch (op) {
            case OP_ADD_I:
                rop = ROP_ADD_I;
                break;
            case OP_SUB_I:
                rop = ROP_SUB_I;
                break;
            case OP_MUL_I:
                rop = ROP_MUL_I;
                break;
            case OP_IDIV_I:
                rop = ROP_IDIV_I;
                break;
            default:
                rop = ROP_MOD_I;
                break;
            }
            fc_emit_3reg(&fc, rop, dst, a, b);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Float binary arithmetic --- */
        case OP_ADD_F:
        case OP_SUB_F:
        case OP_MUL_F:
        case OP_DIV_F: {
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            uint8_t rop;
            switch (op) {
            case OP_ADD_F:
                rop = ROP_ADD_F;
                break;
            case OP_SUB_F:
                rop = ROP_SUB_F;
                break;
            case OP_MUL_F:
                rop = ROP_MUL_F;
                break;
            default:
                rop = ROP_DIV_F;
                break;
            }
            fc_emit_3reg(&fc, rop, dst, a, b);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Unary --- */
        case OP_NEG_I:
        case OP_NEG_F:
        case OP_NOT:
        case OP_INV: {
            uint8_t src = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            uint8_t rop;
            switch (op) {
            case OP_NEG_I:
                rop = ROP_NEG_I;
                break;
            case OP_NEG_F:
                rop = ROP_NEG_F;
                break;
            case OP_NOT:
                rop = ROP_NOT;
                break;
            default:
                rop = ROP_INV;
                break;
            }
            fc_emit_2reg(&fc, rop, dst, src);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Bitwise --- */
        case OP_AND:
        case OP_OR:
        case OP_XOR:
        case OP_SHL:
        case OP_SHR: {
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            uint8_t rop;
            switch (op) {
            case OP_AND:
                rop = ROP_AND;
                break;
            case OP_OR:
                rop = ROP_OR;
                break;
            case OP_XOR:
                rop = ROP_XOR;
                break;
            case OP_SHL:
                rop = ROP_SHL;
                break;
            default:
                rop = ROP_SHR;
                break;
            }
            fc_emit_3reg(&fc, rop, dst, a, b);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Integer comparisons (produce 0/1) --- */
        case OP_EQ_I:
        case OP_NE_I:
        case OP_LT_I:
        case OP_GT_I:
        case OP_LE_I:
        case OP_GE_I: {
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            uint8_t rop;
            switch (op) {
            case OP_EQ_I:
                rop = ROP_EQ_I;
                break;
            case OP_NE_I:
                rop = ROP_NE_I;
                break;
            case OP_LT_I:
                rop = ROP_LT_I;
                break;
            case OP_GT_I:
                rop = ROP_GT_I;
                break;
            case OP_LE_I:
                rop = ROP_LE_I;
                break;
            default:
                rop = ROP_GE_I;
                break;
            }
            fc_emit_3reg(&fc, rop, dst, a, b);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Type conversion --- */
        case OP_CVT_I2F: {
            uint8_t src = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit_2reg(&fc, ROP_CVT_I2F, dst, src);
            fc_sim_push(&fc, dst);
            break;
        }
        case OP_CVT_F2I: {
            uint8_t src = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit_2reg(&fc, ROP_CVT_F2I, dst, src);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- Fused fixed-point --- */
        case OP_MATH_SQRDIV:
        case OP_MATH_SQRSHR: {
            uint8_t bits = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit(&fc, op == OP_MATH_SQRDIV ? ROP_SQRDIV : ROP_SQRSHR);
            fc_emit(&fc, dst);
            fc_emit(&fc, a);
            fc_emit(&fc, bits);
            fc_sim_push(&fc, dst);
            break;
        }
        case OP_MATH_MULDIV:
        case OP_MATH_MULSHR: {
            uint8_t bits = fc_sim_pop(&fc);
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit(&fc, op == OP_MATH_MULDIV ? ROP_MULDIV : ROP_MULSHR);
            fc_emit(&fc, dst);
            fc_emit(&fc, a);
            fc_emit(&fc, b);
            fc_emit(&fc, bits);
            fc_sim_push(&fc, dst);
            break;
        }
        case OP_MATH_MULSHRADD: {
            uint8_t c = fc_sim_pop(&fc);
            uint8_t bits = fc_sim_pop(&fc);
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit(&fc, ROP_MULSHRADD);
            fc_emit(&fc, dst);
            fc_emit(&fc, a);
            fc_emit(&fc, b);
            fc_emit(&fc, bits);
            fc_emit(&fc, c);
            fc_sim_push(&fc, dst);
            break;
        }

        /* --- JCMP_I (fused compare+jump) --- */
        case OP_JCMP_I: {
            uint8_t rel = *pc++;
            int16_t off;
            memcpy(&off, pc, 2);
            pc += 2;
            uint8_t b = fc_sim_pop(&fc);
            uint8_t a = fc_sim_pop(&fc);
            uint8_t rop;
            switch (rel) {
            case BC_JCMP_EQ:
                rop = ROP_JCMP_EQ_I;
                break;
            case BC_JCMP_NE:
                rop = ROP_JCMP_NE_I;
                break;
            case BC_JCMP_LT:
                rop = ROP_JCMP_LT_I;
                break;
            case BC_JCMP_GT:
                rop = ROP_JCMP_GT_I;
                break;
            case BC_JCMP_LE:
                rop = ROP_JCMP_LE_I;
                break;
            case BC_JCMP_GE:
                rop = ROP_JCMP_GE_I;
                break;
            default:
                bc_set_error(cs, "'!FAST: unknown JCMP relation %d", rel);
                FC_FAIL;
            }
            /* Compute bytecode target (absolute within loop) */
            uint32_t bc_here = (uint32_t)(pc - base);
            uint32_t bc_target = (uint32_t)((int32_t)bc_here + off);

            fc_emit(&fc, rop);
            fc_emit(&fc, a);
            fc_emit(&fc, b);
            uint32_t fixup_addr = fc.rop_len;

            if (bc_target <= bc_off) {
                /* Backward jump — target already mapped */
                int16_t rop_off = (int16_t)((int32_t)fc.bc_to_rop[bc_target] - (int32_t)(fc.rop_len + 2));
                fc_emit_i16(&fc, rop_off);
            } else {
                /* Forward jump — add fixup */
                fc_emit_i16(&fc, 0); /* placeholder */
                fc_add_fixup(&fc, fixup_addr, bc_target);
            }
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }

        /* --- JZ / JNZ --- */
        case OP_JZ:
        case OP_JNZ: {
            int16_t off;
            memcpy(&off, pc, 2);
            pc += 2;
            uint8_t src = fc_sim_pop(&fc);
            uint8_t rop = (op == OP_JZ) ? ROP_JZ : ROP_JNZ;
            uint32_t bc_here = (uint32_t)(pc - base);
            uint32_t bc_target = (uint32_t)((int32_t)bc_here + off);

            fc_emit(&fc, rop);
            fc_emit(&fc, src);
            uint32_t fixup_addr = fc.rop_len;

            if (bc_target <= bc_off) {
                int16_t rop_off = (int16_t)((int32_t)fc.bc_to_rop[bc_target] - (int32_t)(fc.rop_len + 2));
                fc_emit_i16(&fc, rop_off);
            } else {
                fc_emit_i16(&fc, 0);
                fc_add_fixup(&fc, fixup_addr, bc_target);
            }
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }

        /* --- JMP --- */
        case OP_JMP: {
            int16_t off;
            memcpy(&off, pc, 2);
            pc += 2;
            uint32_t bc_here = (uint32_t)(pc - base);
            uint32_t bc_target = (uint32_t)((int32_t)bc_here + off);

            /* If jumping past loop end, this is an exit */
            if (bc_target >= fc.bc_len) {
                fc_emit(&fc, ROP_EXIT);
            } else {
                fc_emit(&fc, ROP_JMP);
                uint32_t fixup_addr = fc.rop_len;
                if (bc_target <= bc_off) {
                    int16_t rop_off = (int16_t)((int32_t)fc.bc_to_rop[bc_target] - (int32_t)(fc.rop_len + 2));
                    fc_emit_i16(&fc, rop_off);
                } else {
                    fc_emit_i16(&fc, 0);
                    fc_add_fixup(&fc, fixup_addr, bc_target);
                }
            }
            break;
        }

        /* --- INC_I (increment variable) --- */
        case OP_INC_I: {
            uint16_t raw_slot;
            memcpy(&raw_slot, pc, 2);
            pc += 2;
            int is_local = (raw_slot & 0x8000u) != 0;
            uint16_t slot = raw_slot & 0x7FFFu;
            uint8_t delta = fc_sim_pop(&fc);
            uint8_t dst = is_local ? (uint8_t)slot : fc_global_reg(&fc, slot);
            fc_emit_3reg(&fc, ROP_ADD_I, dst, dst, delta);
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }

        /* --- MOV_VAR --- */
        case OP_MOV_VAR: {
            uint8_t kind = *pc++;
            uint16_t src_raw;
            memcpy(&src_raw, pc, 2);
            pc += 2;
            uint16_t dst_raw;
            memcpy(&dst_raw, pc, 2);
            pc += 2;
            int src_local = (src_raw & 0x8000u) != 0;
            int dst_local = (dst_raw & 0x8000u) != 0;
            uint16_t src_slot = src_raw & 0x7FFFu;
            uint16_t dst_slot = dst_raw & 0x7FFFu;
            (void)kind; /* type doesn't matter for int/float move */
            uint8_t src_r = src_local ? (uint8_t)src_slot : fc_global_reg(&fc, src_slot);
            uint8_t dst_r = dst_local ? (uint8_t)dst_slot : fc_global_reg(&fc, dst_slot);
            if (src_r != dst_r)
                fc_emit_2reg(&fc, ROP_MOV, dst_r, src_r);
            break;
        }

        /* --- 1D Array access --- */
        case OP_LOAD_LOCAL_ARR_I:
        case OP_LOAD_LOCAL_ARR_F:
        case OP_LOAD_ARR_I:
        case OP_LOAD_ARR_F: {
            uint16_t slot;
            memcpy(&slot, pc, 2);
            pc += 2;
            uint8_t ndim = *pc++;
            if (ndim != 1) {
                bc_set_error(cs, "'!FAST: only 1D arrays supported (got %dD)", ndim);
                FC_FAIL;
            }
            uint8_t is_local = (op == OP_LOAD_LOCAL_ARR_I || op == OP_LOAD_LOCAL_ARR_F);
            uint8_t is_float = (op == OP_LOAD_LOCAL_ARR_F || op == OP_LOAD_ARR_F);
            uint8_t arr_idx = fc_array_ref(&fc, is_local, slot);
            uint8_t idx_reg = fc_sim_pop(&fc);
            uint8_t dst = fc_alloc_temp(&fc);
            fc_emit(&fc, is_float ? ROP_LOAD_ARR_F : ROP_LOAD_ARR_I);
            fc_emit(&fc, dst);
            fc_emit(&fc, arr_idx);
            fc_emit(&fc, idx_reg);
            fc_sim_push(&fc, dst);
            break;
        }
        case OP_STORE_LOCAL_ARR_I:
        case OP_STORE_LOCAL_ARR_F:
        case OP_STORE_ARR_I:
        case OP_STORE_ARR_F: {
            uint16_t slot;
            memcpy(&slot, pc, 2);
            pc += 2;
            uint8_t ndim = *pc++;
            if (ndim != 1) {
                bc_set_error(cs, "'!FAST: only 1D arrays supported (got %dD)", ndim);
                FC_FAIL;
            }
            uint8_t is_local = (op == OP_STORE_LOCAL_ARR_I || op == OP_STORE_LOCAL_ARR_F);
            uint8_t is_float = (op == OP_STORE_LOCAL_ARR_F || op == OP_STORE_ARR_F);
            uint8_t val_reg = fc_sim_pop(&fc);
            uint8_t idx_reg = fc_sim_pop(&fc);
            uint8_t arr_idx = fc_array_ref(&fc, is_local, slot);
            fc_emit(&fc, is_float ? ROP_STORE_ARR_F : ROP_STORE_ARR_I);
            fc_emit(&fc, val_reg);
            fc_emit(&fc, arr_idx);
            fc_emit(&fc, idx_reg);
            if (fc.sim_sp < 0) fc_reset_temps(&fc);
            break;
        }

        /* --- Housekeeping (skip or convert) --- */
        case OP_LINE:
        case OP_LINE_N: {
            uint16_t line;
            memcpy(&line, pc, 2);
            pc += op == OP_LINE_N ? 4 : 2;
            fc.last_line = line;
            break; /* skip — no micro-op needed */
        }
        case OP_STMT:
            pc += 2;
            break;
        case OP_STMT_COUNT:
            break;
        case OP_CHECKINT:
            fc_emit(&fc, ROP_CHECKINT);
            break;

        /* --- Unsupported — fail conversion --- */
        default:
            if (op >= OP_BRIDGE_CMD && op <= OP_BRIDGE_FUN_S)
                bc_set_error(cs, "'!FAST: line %d is run by the interpreter", fc.last_line);
            else
                bc_set_error(cs, "'!FAST: unsupported opcode 0x%02X at line %d", op, fc.last_line);
            FC_FAIL;
        }
    }

    /* Record final bc_to_rop mapping entry (for forward jumps to loop end) */
    fc.bc_to_rop[fc.bc_len] = (uint16_t)fc.rop_len;

    if (fc.rop_overflow) {
        bc_set_error(cs, "'!FAST loop output too large");
        FC_FAIL;
    }

    /* Patch forward jump fixups */
    for (int i = 0; i < fc.fixup_count; i++) {
        uint32_t rop_addr = fc.fixups[i].rop_addr;
        uint32_t bc_target = fc.fixups[i].bc_target;
        uint16_t rop_target;
        if (bc_target >= fc.bc_len) {
            /* Target is past loop end — point to EXIT at the end */
            rop_target = (uint16_t)fc.rop_len;
        } else {
            rop_target = fc.bc_to_rop[bc_target];
            if (rop_target == 0xFFFF) {
                bc_set_error(cs, "'!FAST: jump target offset %u not mapped", bc_target);
                FC_FAIL;
            }
        }
        int16_t rel = (int16_t)((int32_t)rop_target - (int32_t)(rop_addr + 2));
        fc.rop[rop_addr] = rel & 0xFF;
        fc.rop[rop_addr + 1] = (rel >> 8) & 0xFF;
    }

    /* Append EXIT at the end (for forward jumps that target loop exit) */
    fc_emit(&fc, ROP_EXIT);

    if (fc.max_regs > MAX_FAST_REGS) {
        bc_set_limit_error(cs, "'!FAST: too many registers needed (%d > %d)", fc.max_regs, MAX_FAST_REGS);
        FC_FAIL;
    }

    /* --- Replace loop bytecode with OP_FAST_LOOP --- */
    source_truncate_code(cs, loop_start);

    /* Calculate total payload size */
    uint32_t global_map_size = fc.nglobals * 2;
    uint32_t array_map_size = fc.narrays * 3;  /* is_local:8 + slot:16 per array */
    uint32_t const_data_size = fc.nconsts * 9; /* type:8 + value:64 per const */
    uint32_t total_payload = 5 + global_map_size + array_map_size + const_data_size + fc.rop_len;
    /* header: nregs:8 nlocals:8 nglobals:8 nconsts:8 narrays:8 = 5 bytes */

    bc_emit_byte(cs, OP_FAST_LOOP);
    bc_emit_u16(cs, (uint16_t)total_payload);
    bc_emit_byte(cs, (uint8_t)fc.max_regs);
    bc_emit_byte(cs, (uint8_t)fc.nlocals);
    bc_emit_byte(cs, (uint8_t)fc.nglobals);
    bc_emit_byte(cs, (uint8_t)fc.nconsts);
    bc_emit_byte(cs, (uint8_t)fc.narrays);

    /* Global register map */
    for (int i = 0; i < fc.nglobals; i++)
        bc_emit_u16(cs, fc.globals[i].slot);

    /* Array reference map */
    for (int i = 0; i < fc.narrays; i++) {
        bc_emit_byte(cs, fc.arrays[i].is_local);
        bc_emit_u16(cs, fc.arrays[i].slot);
    }

    /* Constant data */
    for (int i = 0; i < fc.nconsts; i++) {
        bc_emit_byte(cs, fc.consts[i].type);
        if (fc.consts[i].type == T_INT)
            bc_emit_i64(cs, fc.consts[i].ival);
        else {
            MMFLOAT fv = fc.consts[i].fval;
            bc_emit_f64(cs, fv);
        }
    }

    /* Micro-ops */
    for (uint32_t i = 0; i < fc.rop_len; i++)
        bc_emit_byte(cs, fc.rop[i]);

    FC_OK;

fc_cleanup:
#undef fc
#undef FC_FAIL
#undef FC_OK
    BC_COMPILER_FREE(fcp);
    return fc_result;
}

/* ======================================================================
 * '!ASM inline assembler — text to register micro-ops
 * ====================================================================== */

/* Assembler state */
typedef struct {
    uint8_t rop[4096]; /* micro-op output buffer */
    uint32_t rop_len;

    int nlocals; /* regs 0..nlocals-1 = local frame slots */

    /* Constant pool */
    struct {
        int64_t ival;
        double fval;
        uint8_t type;
    } consts[32];
    int nconsts;

    /* Array reference map */
    struct {
        uint8_t is_local;
        uint16_t slot;
    } arrays[16];
    int narrays;

    int max_regs; /* high-water mark */

    /* Labels */
    struct {
        char name[32];
        uint32_t rop_addr;
        int defined;
    } labels[64];
    int nlabels;

    /* Forward jump fixups (label-based) */
    struct {
        uint32_t rop_addr;
        int label_idx;
    } fixups[128];
    int fixup_count;
} AsmCtx;

static void asm_emit(AsmCtx * ctx, uint8_t b) {
    if (ctx->rop_len < sizeof(ctx->rop)) ctx->rop[ctx->rop_len++] = b;
}

static void asm_emit_i16(AsmCtx * ctx, int16_t v) {
    asm_emit(ctx, (uint8_t)(v & 0xFF));
    asm_emit(ctx, (uint8_t)((v >> 8) & 0xFF));
}

/* Find or create a label entry. Returns index. */
static int asm_find_label(AsmCtx * ctx, const char * name) {
    for (int i = 0; i < ctx->nlabels; i++) {
        if (strncasecmp(ctx->labels[i].name, name, 31) == 0) return i;
    }
    if (ctx->nlabels >= 64) return -1;
    int idx = ctx->nlabels++;
    strncpy(ctx->labels[idx].name, name, 31);
    ctx->labels[idx].name[31] = '\0';
    /* Lowercase for case-insensitive matching */
    for (char * c = ctx->labels[idx].name; *c; c++) *c = tolower((unsigned char)*c);
    ctx->labels[idx].rop_addr = 0;
    ctx->labels[idx].defined = 0;
    return idx;
}

/* Find or create a constant register (integer) */
static uint8_t asm_const_reg_i(AsmCtx * ctx, int64_t val) {
    int base = ctx->nlocals;
    for (int i = 0; i < ctx->nconsts; i++) {
        if (ctx->consts[i].type == T_INT && ctx->consts[i].ival == val)
            return (uint8_t)(base + i);
    }
    if (ctx->nconsts >= 32) return 0;
    int idx = ctx->nconsts++;
    ctx->consts[idx].type = T_INT;
    ctx->consts[idx].ival = val;
    int total = ctx->nlocals + ctx->nconsts;
    if (total > ctx->max_regs) ctx->max_regs = total;
    return (uint8_t)(base + idx);
}

/* Find or create a constant register (float) */
static uint8_t asm_const_reg_f(AsmCtx * ctx, double val) {
    int base = ctx->nlocals;
    for (int i = 0; i < ctx->nconsts; i++) {
        if (ctx->consts[i].type == T_NBR) {
            int64_t a, b;
            memcpy(&a, &ctx->consts[i].fval, 8);
            memcpy(&b, &val, 8);
            if (a == b) return (uint8_t)(base + i);
        }
    }
    if (ctx->nconsts >= 32) return 0;
    int idx = ctx->nconsts++;
    ctx->consts[idx].type = T_NBR;
    ctx->consts[idx].fval = val;
    int total = ctx->nlocals + ctx->nconsts;
    if (total > ctx->max_regs) ctx->max_regs = total;
    return (uint8_t)(base + idx);
}

/* Emit a jump to a label (forward or backward). Adds fixup if forward. */
static void asm_emit_jump_to_label(AsmCtx * ctx, int label_idx) {
    if (ctx->labels[label_idx].defined) {
        /* Backward reference — compute relative offset */
        int16_t rel = (int16_t)((int32_t)ctx->labels[label_idx].rop_addr -
                                (int32_t)(ctx->rop_len + 2));
        asm_emit_i16(ctx, rel);
    } else {
        /* Forward reference — fixup later */
        if (ctx->fixup_count < 128) {
            ctx->fixups[ctx->fixup_count].rop_addr = ctx->rop_len;
            ctx->fixups[ctx->fixup_count].label_idx = label_idx;
            ctx->fixup_count++;
        }
        asm_emit_i16(ctx, 0); /* placeholder */
    }
}

/* Skip whitespace and comments in an assembly line */
static void asm_skip_ws(const char ** pp) {
    while (**pp == ' ' || **pp == '\t') (*pp)++;
}

/* Whether the text after a label's name ends its definition: a colon, or
 * nothing but a comment. A program run from memory is listed from its
 * tokenised form, where `.name:` has become `.name` (the tokeniser takes
 * the colon for a statement separator), and no mnemonic starts with '.'. */
static int asm_label_def_end(const char * p) {
    if (*p == ':') return 1;
    asm_skip_ws(&p);
    return *p == '\0' || *p == ';';
}

/* Parse an identifier (alphanumeric + underscore + dot for mnemonics, case-insensitive) */
static int asm_parse_ident(const char ** pp, char * buf, int bufsz) {
    const char * p = *pp;
    int len = 0;
    while (*p && (isalnum((unsigned char)*p) || *p == '_' || *p == '.') && len < bufsz - 1) {
        buf[len++] = tolower((unsigned char)*p);
        p++;
    }
    buf[len] = '\0';
    *pp = p;
    return len;
}

/*
 * Resolve an operand name:
 *  1. Check .const names
 *  2. Check local variable names (suffix-stripped)
 * Returns register index, or -1 if not found.
 */
typedef struct {
    char name[32];
    uint8_t reg;
    int is_const; /* 1 if this is a .const entry */
} AsmName;

static int asm_resolve_operand(AsmCtx * ctx, AsmName * names, int nnames,
                               BCCompiler * cs, const char * ident, int * is_const_out) {
    *is_const_out = 0;

    /* 1. Check .const names first */
    for (int i = 0; i < nnames; i++) {
        if (names[i].is_const && strncasecmp(names[i].name, ident, 31) == 0) {
            *is_const_out = 1;
            return names[i].reg;
        }
    }

    /* 2. Check local variables (suffix-stripped) */
    for (int i = 0; i < nnames; i++) {
        if (!names[i].is_const && strncasecmp(names[i].name, ident, 31) == 0) {
            return names[i].reg;
        }
    }

    return -1;
}

/*
 * Assemble lines and emit OP_FAST_LOOP block.
 */
static void source_assemble_block(BCSourceFrontend * fe, BCCompiler * cs) {
    if (cs->current_subfun < 0) {
        bc_set_error(cs, "'!ASM must be inside a SUB or FUNCTION");
        return;
    }

    /* Heap-allocate: AsmCtx is large */
    AsmCtx * ctx = (AsmCtx *)BC_COMPILER_ALLOC(sizeof(AsmCtx));
    if (!ctx) {
        bc_set_limit_error(cs, "'!ASM: out of memory");
        return;
    }
    memset(ctx, 0, sizeof(*ctx));

    ctx->nlocals = cs->local_count;
    ctx->max_regs = ctx->nlocals;

    /* Build name table from locals (params + LOCAL vars, suffix-stripped) */
    AsmName names[MAX_FAST_REGS];
    int nnames = 0;

    for (int i = 0; i < (int)cs->local_count && nnames < MAX_FAST_REGS; i++) {
        char stripped[MAXVARLEN + 1];
        int slen = (int)strlen(cs->locals[i].name);
        /* Strip type suffix */
        if (slen > 0) {
            char last = cs->locals[i].name[slen - 1];
            if (last == '%' || last == '!' || last == '$') slen--;
        }
        /* Strip () for arrays */
        if (slen >= 2 && cs->locals[i].name[slen - 2] == '(' && cs->locals[i].name[slen - 1] == ')') slen -= 2;
        if (slen > 31) slen = 31;
        memcpy(stripped, cs->locals[i].name, slen);
        stripped[slen] = '\0';

        strncpy(names[nnames].name, stripped, 31);
        names[nnames].name[31] = '\0';
        names[nnames].reg = (uint8_t)i;
        names[nnames].is_const = 0;
        nnames++;
    }

    /* Two-pass: first pass processes .const and .array directives + label definitions.
     * Second pass assembles instructions. */

    /* --- Pass 1: directives and labels --- */
    for (int ln = 0; ln < fe->asm_line_count; ln++) {
        const char * p = fe->asm_lines[ln];
        asm_skip_ws(&p);

        /* Skip empty lines and comments */
        if (*p == '\0' || *p == ';') continue;

        /* .const directive */
        if (*p == '.' && strncasecmp(p + 1, "const", 5) == 0 && !isalnum((unsigned char)p[6])) {
            p += 6;
            asm_skip_ws(&p);

            char cname[32];
            int clen = asm_parse_ident(&p, cname, sizeof(cname));
            if (clen == 0) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: expected constant name after .const");
                goto asm_cleanup;
            }

            asm_skip_ws(&p);
            if (*p == ',') p++;
            asm_skip_ws(&p);

            /* Parse value (integer or float) */
            int is_negative = 0;
            if (*p == '-') {
                is_negative = 1;
                p++;
            }

            /* Check if it's a float (contains '.') */
            const char * vstart = p;
            int has_dot = 0;
            while (*p && *p != ';' && *p != ',' && *p != ' ' && *p != '\t') {
                if (*p == '.') has_dot = 1;
                p++;
            }
            char vbuf[64];
            int vlen = (int)(p - vstart);
            if (vlen > 63) vlen = 63;
            memcpy(vbuf, vstart, vlen);
            vbuf[vlen] = '\0';

            uint8_t reg;
            if (has_dot) {
                double fv = strtod(vbuf, NULL);
                if (is_negative) fv = -fv;
                reg = asm_const_reg_f(ctx, fv);
            } else {
                int64_t iv = strtoll(vbuf, NULL, 10);
                if (is_negative) iv = -iv;
                reg = asm_const_reg_i(ctx, iv);
            }

            /* Add to name table */
            if (nnames < MAX_FAST_REGS) {
                strncpy(names[nnames].name, cname, 31);
                names[nnames].name[31] = '\0';
                names[nnames].reg = reg;
                names[nnames].is_const = 1;
                nnames++;
            }
            continue;
        }

        /* .array directive */
        if (*p == '.' && strncasecmp(p + 1, "array", 5) == 0 && !isalnum((unsigned char)p[6])) {
            p += 6;
            asm_skip_ws(&p);

            /* Parse full BASIC name including suffix and parens: e.g. buf%() */
            char fullname[MAXVARLEN + 1];
            int flen = 0;
            while (*p && *p != ';' && *p != ' ' && *p != '\t' && flen < MAXVARLEN) {
                fullname[flen++] = *p++;
            }
            fullname[flen] = '\0';

            /* Must end with () — strip them to get the lookup name */
            if (flen < 3 || fullname[flen - 2] != '(' || fullname[flen - 1] != ')') {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: .array name must include type suffix and (), e.g. buf%%()");
                goto asm_cleanup;
            }

            /* Find the array in locals or globals */
            /* The full name with suffix but without () is used for lookup */
            char lookup_name[MAXVARLEN + 1];
            memcpy(lookup_name, fullname, flen - 2);
            lookup_name[flen - 2] = '\0';
            int lookup_len = flen - 2;

            /* Also need the name with () for array matching */
            int is_local = 0;
            uint16_t slot = 0xFFFF;

            /* Check locals first */
            if (cs->current_subfun >= 0) {
                for (int i = 0; i < (int)cs->local_count; i++) {
                    /* locals include suffix in name, check with parens stripped */
                    if (strncasecmp(cs->locals[i].name, fullname, flen) == 0 &&
                        cs->locals[i].name[flen] == '\0') {
                        is_local = 1;
                        slot = (uint16_t)i;
                        break;
                    }
                    /* Also try matching without parens (local name might not have them) */
                    if (strncasecmp(cs->locals[i].name, lookup_name, lookup_len) == 0 &&
                        (cs->locals[i].name[lookup_len] == '\0' ||
                         (cs->locals[i].name[lookup_len] == '(' && cs->locals[i].name[lookup_len + 1] == ')')) &&
                        cs->locals[i].is_array) {
                        is_local = 1;
                        slot = (uint16_t)i;
                        break;
                    }
                }
            }

            if (slot == 0xFFFF) {
                /* Check globals */
                slot = bc_find_slot(cs, fullname, flen);
                if (slot == 0xFFFF) {
                    /* Try without parens */
                    slot = bc_find_slot(cs, lookup_name, lookup_len);
                }
                if (slot == 0xFFFF) {
                    cs->current_line = fe->asm_line_nos[ln];
                    bc_set_error(cs, "'!ASM: array '%s' not found", fullname);
                    goto asm_cleanup;
                }
            }

            /* Add to array map */
            if (ctx->narrays >= 16) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_limit_error(cs, "'!ASM: too many arrays (max 16)");
                goto asm_cleanup;
            }
            ctx->arrays[ctx->narrays].is_local = (uint8_t)is_local;
            ctx->arrays[ctx->narrays].slot = slot;
            ctx->narrays++;

            continue;
        }

        /* Label definition: .name: (or .name alone on its line) */
        if (*p == '.') {
            const char * lstart = p + 1;
            const char * lend = lstart;
            while (*lend && (isalnum((unsigned char)*lend) || *lend == '_')) lend++;
            if (lend > lstart && asm_label_def_end(lend)) {
                /* It's a label definition — just record it (positions filled in pass 2) */
                /* We don't record positions here since we haven't assembled yet */
                continue;
            }
        }

        /* Everything else is an instruction — skip in pass 1 */
    }

    /* --- Pass 2: assemble instructions --- */
    for (int ln = 0; ln < fe->asm_line_count; ln++) {
        const char * p = fe->asm_lines[ln];
        asm_skip_ws(&p);

        if (*p == '\0' || *p == ';') continue;

        /* Skip .const and .array directives */
        if (*p == '.' && strncasecmp(p + 1, "const", 5) == 0 && !isalnum((unsigned char)p[6])) continue;
        if (*p == '.' && strncasecmp(p + 1, "array", 5) == 0 && !isalnum((unsigned char)p[6])) continue;

        /* Label definition */
        if (*p == '.') {
            const char * lstart = p + 1;
            const char * lend = lstart;
            while (*lend && (isalnum((unsigned char)*lend) || *lend == '_')) lend++;
            if (lend > lstart && asm_label_def_end(lend)) {
                char lname[32];
                int ll = (int)(lend - lstart);
                if (ll > 31) ll = 31;
                for (int i = 0; i < ll; i++) lname[i] = tolower((unsigned char)lstart[i]);
                lname[ll] = '\0';

                int idx = asm_find_label(ctx, lname);
                if (idx < 0) {
                    cs->current_line = fe->asm_line_nos[ln];
                    bc_set_limit_error(cs, "'!ASM: too many labels");
                    goto asm_cleanup;
                }
                if (ctx->labels[idx].defined) {
                    cs->current_line = fe->asm_line_nos[ln];
                    bc_set_error(cs, "'!ASM: duplicate label '.%s'", lname);
                    goto asm_cleanup;
                }
                ctx->labels[idx].defined = 1;
                ctx->labels[idx].rop_addr = ctx->rop_len;
                continue;
            }
        }

        /* Parse mnemonic */
        char mnemonic[16];
        int mlen = asm_parse_ident(&p, mnemonic, sizeof(mnemonic));
        if (mlen == 0) {
            cs->current_line = fe->asm_line_nos[ln];
            bc_set_error(cs, "'!ASM: expected instruction mnemonic");
            goto asm_cleanup;
        }
        asm_skip_ws(&p);

/* Helper: parse one operand (name, literal, or label) */
#define ASM_MAX_OPERANDS 6
        char operands[ASM_MAX_OPERANDS][32];
        int op_is_label[ASM_MAX_OPERANDS];
        int nops = 0;

        while (*p && *p != ';' && nops < ASM_MAX_OPERANDS) {
            asm_skip_ws(&p);
            if (*p == '\0' || *p == ';') break;

            op_is_label[nops] = 0;

            if (*p == '.') {
                /* Label reference */
                p++; /* skip '.' */
                char lname[32];
                int ll = 0;
                while (*p && (isalnum((unsigned char)*p) || *p == '_') && ll < 31) {
                    lname[ll++] = tolower((unsigned char)*p);
                    p++;
                }
                lname[ll] = '\0';
                strncpy(operands[nops], lname, 31);
                operands[nops][31] = '\0';
                op_is_label[nops] = 1;
                nops++;
            } else if (*p == '-' || isdigit((unsigned char)*p)) {
                /* Integer or float literal */
                char litbuf[64];
                int llen = 0;
                if (*p == '-') litbuf[llen++] = *p++;
                int has_dot = 0;
                while (*p && (isdigit((unsigned char)*p) || *p == '.') && llen < 63) {
                    if (*p == '.') has_dot = 1;
                    litbuf[llen++] = *p++;
                }
                litbuf[llen] = '\0';

                uint8_t reg;
                if (has_dot) {
                    reg = asm_const_reg_f(ctx, strtod(litbuf, NULL));
                } else {
                    reg = asm_const_reg_i(ctx, strtoll(litbuf, NULL, 10));
                }
                snprintf(operands[nops], 32, "%d", (int)reg);
                /* Mark as already resolved (negative = raw register) */
                op_is_label[nops] = -1; /* special: raw register index */
                nops++;
            } else if (isalpha((unsigned char)*p) || *p == '_') {
                /* Name (variable or constant) */
                char name[32];
                asm_parse_ident(&p, name, sizeof(name));
                strncpy(operands[nops], name, 31);
                operands[nops][31] = '\0';
                nops++;
            } else {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: unexpected character '%c'", *p);
                goto asm_cleanup;
            }

            asm_skip_ws(&p);
            if (*p == ',') {
                p++;
                asm_skip_ws(&p);
            }
        }

        /* Resolve name operands to register indices */
        uint8_t regs[ASM_MAX_OPERANDS];
        int reg_is_const[ASM_MAX_OPERANDS];
        int label_indices[ASM_MAX_OPERANDS];
        memset(regs, 0, sizeof(regs));
        memset(reg_is_const, 0, sizeof(reg_is_const));
        memset(label_indices, -1, sizeof(label_indices));

        for (int i = 0; i < nops; i++) {
            if (op_is_label[i] == 1) {
                /* Label — find/create label entry */
                label_indices[i] = asm_find_label(ctx, operands[i]);
                if (label_indices[i] < 0) {
                    cs->current_line = fe->asm_line_nos[ln];
                    bc_set_limit_error(cs, "'!ASM: too many labels");
                    goto asm_cleanup;
                }
            } else if (op_is_label[i] == -1) {
                /* Raw register index (from literal) */
                regs[i] = (uint8_t)atoi(operands[i]);
                reg_is_const[i] = 1; /* literals are constants */
            } else {
                /* Name — resolve */
                int is_const = 0;
                int reg = asm_resolve_operand(ctx, names, nnames, cs, operands[i], &is_const);
                if (reg < 0) {
                    cs->current_line = fe->asm_line_nos[ln];
                    bc_set_error(cs, "'!ASM: unknown name '%s'", operands[i]);
                    goto asm_cleanup;
                }
                regs[i] = (uint8_t)reg;
                reg_is_const[i] = is_const;
            }
        }

/* Resolve array operands for array instructions */
/* Find array index by bare name (match against .array declarations) */
#define ASM_RESOLVE_ARRAY(op_idx)                                                             \
    do {                                                                                      \
        int found = -1;                                                                       \
        /* Search for the bare name among declared arrays */                                  \
        for (int ai = 0; ai < ctx->narrays; ai++) {                                           \
            /* Match bare name: strip suffix from locals[slot].name or slots[slot].name */    \
            uint16_t aslot = ctx->arrays[ai].slot;                                            \
            const char * aname = NULL;                                                        \
            if (ctx->arrays[ai].is_local) {                                                   \
                aname = cs->locals[aslot].name;                                               \
            } else {                                                                          \
                aname = cs->slots[aslot].name;                                                \
            }                                                                                 \
            /* Extract bare name (no suffix, no parens) */                                    \
            char bare[32];                                                                    \
            int bl = 0;                                                                       \
            while (aname[bl] && isalnum((unsigned char)aname[bl]) && bl < 31) {               \
                bare[bl] = tolower((unsigned char)aname[bl]);                                 \
                bl++;                                                                         \
            }                                                                                 \
            bare[bl] = '\0';                                                                  \
            if (strncasecmp(bare, operands[op_idx], 31) == 0) {                               \
                found = ai;                                                                   \
                break;                                                                        \
            }                                                                                 \
        }                                                                                     \
        if (found < 0) {                                                                      \
            cs->current_line = fe->asm_line_nos[ln];                                          \
            bc_set_error(cs, "'!ASM: array '%s' not declared with .array", operands[op_idx]); \
            goto asm_cleanup;                                                                 \
        }                                                                                     \
        regs[op_idx] = (uint8_t)found;                                                        \
    } while (0)

/* Check destination is not a constant */
#define ASM_CHECK_DST(idx)                                                           \
    do {                                                                             \
        if (reg_is_const[idx]) {                                                     \
            cs->current_line = fe->asm_line_nos[ln];                                 \
            bc_set_error(cs, "'!ASM: cannot write to constant '%s'", operands[idx]); \
            goto asm_cleanup;                                                        \
        }                                                                            \
    } while (0)

        /* Instruction dispatch */
        /* 3-register integer arithmetic: addi, subi, muli, divi, modi */
        if (strcmp(mnemonic, "addi") == 0 || strcmp(mnemonic, "subi") == 0 ||
            strcmp(mnemonic, "muli") == 0 || strcmp(mnemonic, "divi") == 0 ||
            strcmp(mnemonic, "modi") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 3 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "addi") == 0)
                rop = ROP_ADD_I;
            else if (strcmp(mnemonic, "subi") == 0)
                rop = ROP_SUB_I;
            else if (strcmp(mnemonic, "muli") == 0)
                rop = ROP_MUL_I;
            else if (strcmp(mnemonic, "divi") == 0)
                rop = ROP_IDIV_I;
            else
                rop = ROP_MOD_I;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        }
        /* 3-register float arithmetic: addf, subf, mulf, divf */
        else if (strcmp(mnemonic, "addf") == 0 || strcmp(mnemonic, "subf") == 0 ||
                 strcmp(mnemonic, "mulf") == 0 || strcmp(mnemonic, "divf") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 3 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "addf") == 0)
                rop = ROP_ADD_F;
            else if (strcmp(mnemonic, "subf") == 0)
                rop = ROP_SUB_F;
            else if (strcmp(mnemonic, "mulf") == 0)
                rop = ROP_MUL_F;
            else
                rop = ROP_DIV_F;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        }
        /* Unary: negi, negf, not, inv */
        else if (strcmp(mnemonic, "negi") == 0 || strcmp(mnemonic, "negf") == 0 ||
                 strcmp(mnemonic, "not") == 0 || strcmp(mnemonic, "inv") == 0) {
            if (nops != 2) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 2 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "negi") == 0)
                rop = ROP_NEG_I;
            else if (strcmp(mnemonic, "negf") == 0)
                rop = ROP_NEG_F;
            else if (strcmp(mnemonic, "not") == 0)
                rop = ROP_NOT;
            else
                rop = ROP_INV;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
        }
        /* Bitwise: and, or, xor, shl, shr */
        else if (strcmp(mnemonic, "and") == 0 || strcmp(mnemonic, "or") == 0 ||
                 strcmp(mnemonic, "xor") == 0 || strcmp(mnemonic, "shl") == 0 ||
                 strcmp(mnemonic, "shr") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 3 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "and") == 0)
                rop = ROP_AND;
            else if (strcmp(mnemonic, "or") == 0)
                rop = ROP_OR;
            else if (strcmp(mnemonic, "xor") == 0)
                rop = ROP_XOR;
            else if (strcmp(mnemonic, "shl") == 0)
                rop = ROP_SHL;
            else
                rop = ROP_SHR;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        }
        /* Move / convert: mov, cvtif, cvtfi */
        else if (strcmp(mnemonic, "mov") == 0 || strcmp(mnemonic, "cvtif") == 0 ||
                 strcmp(mnemonic, "cvtfi") == 0) {
            if (nops != 2) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 2 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "mov") == 0)
                rop = ROP_MOV;
            else if (strcmp(mnemonic, "cvtif") == 0)
                rop = ROP_CVT_I2F;
            else
                rop = ROP_CVT_F2I;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
        }
        /* Fused fixed-point: sqrshr, mulshr, mulshradd */
        else if (strcmp(mnemonic, "sqrshr") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: sqrshr requires 3 operands (dst, a, bits)");
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            asm_emit(ctx, ROP_SQRSHR);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        } else if (strcmp(mnemonic, "mulshr") == 0) {
            if (nops != 4) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: mulshr requires 4 operands (dst, a, b, bits)");
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            asm_emit(ctx, ROP_MULSHR);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
            asm_emit(ctx, regs[3]);
        } else if (strcmp(mnemonic, "mulshradd") == 0) {
            if (nops != 5) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: mulshradd requires 5 operands (dst, a, b, bits, c)");
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            asm_emit(ctx, ROP_MULSHRADD);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
            asm_emit(ctx, regs[3]);
            asm_emit(ctx, regs[4]);
        }
        /* Integer comparisons: eqi, nei, lti, gti, lei, gei */
        else if (strcmp(mnemonic, "eqi") == 0 || strcmp(mnemonic, "nei") == 0 ||
                 strcmp(mnemonic, "lti") == 0 || strcmp(mnemonic, "gti") == 0 ||
                 strcmp(mnemonic, "lei") == 0 || strcmp(mnemonic, "gei") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires 3 operands", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            uint8_t rop;
            if (strcmp(mnemonic, "eqi") == 0)
                rop = ROP_EQ_I;
            else if (strcmp(mnemonic, "nei") == 0)
                rop = ROP_NE_I;
            else if (strcmp(mnemonic, "lti") == 0)
                rop = ROP_LT_I;
            else if (strcmp(mnemonic, "gti") == 0)
                rop = ROP_GT_I;
            else if (strcmp(mnemonic, "lei") == 0)
                rop = ROP_LE_I;
            else
                rop = ROP_GE_I;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        }
        /* Fused compare-and-jump: jeq, jne, jlt, jgt, jle, jge */
        else if (strcmp(mnemonic, "jeq") == 0 || strcmp(mnemonic, "jne") == 0 ||
                 strcmp(mnemonic, "jlt") == 0 || strcmp(mnemonic, "jgt") == 0 ||
                 strcmp(mnemonic, "jle") == 0 || strcmp(mnemonic, "jge") == 0) {
            if (nops != 3 || label_indices[2] < 0) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires src1, src2, .label", mnemonic);
                goto asm_cleanup;
            }
            uint8_t rop;
            if (strcmp(mnemonic, "jeq") == 0)
                rop = ROP_JCMP_EQ_I;
            else if (strcmp(mnemonic, "jne") == 0)
                rop = ROP_JCMP_NE_I;
            else if (strcmp(mnemonic, "jlt") == 0)
                rop = ROP_JCMP_LT_I;
            else if (strcmp(mnemonic, "jgt") == 0)
                rop = ROP_JCMP_GT_I;
            else if (strcmp(mnemonic, "jle") == 0)
                rop = ROP_JCMP_LE_I;
            else
                rop = ROP_JCMP_GE_I;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit_jump_to_label(ctx, label_indices[2]);
        }
        /* Conditional jump: jz, jnz */
        else if (strcmp(mnemonic, "jz") == 0 || strcmp(mnemonic, "jnz") == 0) {
            if (nops != 2 || label_indices[1] < 0) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires src, .label", mnemonic);
                goto asm_cleanup;
            }
            uint8_t rop = (strcmp(mnemonic, "jz") == 0) ? ROP_JZ : ROP_JNZ;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit_jump_to_label(ctx, label_indices[1]);
        }
        /* 1D Array access: loadi.a, storei.a, loadf.a, storef.a */
        else if (strcmp(mnemonic, "loadi.a") == 0 || strcmp(mnemonic, "loadf.a") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires reg, array, idx", mnemonic);
                goto asm_cleanup;
            }
            ASM_CHECK_DST(0);
            ASM_RESOLVE_ARRAY(1);
            uint8_t rop = (strcmp(mnemonic, "loadi.a") == 0) ? ROP_LOAD_ARR_I : ROP_LOAD_ARR_F;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        } else if (strcmp(mnemonic, "storei.a") == 0 || strcmp(mnemonic, "storef.a") == 0) {
            if (nops != 3) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: %s requires reg, array, idx", mnemonic);
                goto asm_cleanup;
            }
            ASM_RESOLVE_ARRAY(1);
            uint8_t rop = (strcmp(mnemonic, "storei.a") == 0) ? ROP_STORE_ARR_I : ROP_STORE_ARR_F;
            asm_emit(ctx, rop);
            asm_emit(ctx, regs[0]);
            asm_emit(ctx, regs[1]);
            asm_emit(ctx, regs[2]);
        }
        /* Control flow */
        else if (strcmp(mnemonic, "jmp") == 0) {
            if (nops != 1 || label_indices[0] < 0) {
                cs->current_line = fe->asm_line_nos[ln];
                bc_set_error(cs, "'!ASM: jmp requires .label");
                goto asm_cleanup;
            }
            asm_emit(ctx, ROP_JMP);
            asm_emit_jump_to_label(ctx, label_indices[0]);
        } else if (strcmp(mnemonic, "exit") == 0) {
            asm_emit(ctx, ROP_EXIT);
        } else if (strcmp(mnemonic, "checkint") == 0) {
            asm_emit(ctx, ROP_CHECKINT);
        } else {
            cs->current_line = fe->asm_line_nos[ln];
            bc_set_error(cs, "'!ASM: unknown instruction '%s'", mnemonic);
            goto asm_cleanup;
        }

#undef ASM_MAX_OPERANDS
    }

    /* Append implicit ROP_EXIT */
    asm_emit(ctx, ROP_EXIT);

    /* Resolve forward jump fixups */
    for (int i = 0; i < ctx->fixup_count; i++) {
        int li = ctx->fixups[i].label_idx;
        if (!ctx->labels[li].defined) {
            bc_set_error(cs, "'!ASM: undefined label '.%s'", ctx->labels[li].name);
            goto asm_cleanup;
        }
        uint32_t rop_addr = ctx->fixups[i].rop_addr;
        int16_t rel = (int16_t)((int32_t)ctx->labels[li].rop_addr - (int32_t)(rop_addr + 2));
        ctx->rop[rop_addr] = (uint8_t)(rel & 0xFF);
        ctx->rop[rop_addr + 1] = (uint8_t)((rel >> 8) & 0xFF);
    }

    /* Check register limit */
    if (ctx->max_regs > MAX_FAST_REGS) {
        bc_set_limit_error(cs, "'!ASM: too many registers (%d > %d)", ctx->max_regs, MAX_FAST_REGS);
        goto asm_cleanup;
    }

    /* --- Emit OP_FAST_LOOP --- */
    cs->current_line = fe->asm_start_line;
    source_link_stmt(cs);
    bc_add_linemap_entry(cs, (uint16_t)fe->asm_start_line, cs->code_len, 0);
    source_emit_line_marker(cs, fe->asm_start_line);

    uint32_t array_map_size = ctx->narrays * 3;
    uint32_t const_data_size = ctx->nconsts * 9;
    uint32_t total_payload = 5 + array_map_size + const_data_size + ctx->rop_len;

    bc_emit_byte(cs, OP_FAST_LOOP);
    bc_emit_u16(cs, (uint16_t)total_payload);
    bc_emit_byte(cs, (uint8_t)ctx->max_regs);
    bc_emit_byte(cs, (uint8_t)ctx->nlocals);
    bc_emit_byte(cs, 0); /* nglobals = 0, ASM only supports locals */
    bc_emit_byte(cs, (uint8_t)ctx->nconsts);
    bc_emit_byte(cs, (uint8_t)ctx->narrays);

    /* Array reference map */
    for (int i = 0; i < ctx->narrays; i++) {
        bc_emit_byte(cs, ctx->arrays[i].is_local);
        bc_emit_u16(cs, ctx->arrays[i].slot);
    }

    /* Constant data */
    for (int i = 0; i < ctx->nconsts; i++) {
        bc_emit_byte(cs, ctx->consts[i].type);
        if (ctx->consts[i].type == T_INT)
            bc_emit_i64(cs, ctx->consts[i].ival);
        else {
            MMFLOAT fv = ctx->consts[i].fval;
            bc_emit_f64(cs, fv);
        }
    }

    /* Micro-ops */
    for (uint32_t i = 0; i < ctx->rop_len; i++)
        bc_emit_byte(cs, ctx->rop[i]);

asm_cleanup:
#undef ASM_CHECK_DST
#undef ASM_RESOLVE_ARRAY
    BC_COMPILER_FREE(ctx);
}

static void source_compile_do(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    uint32_t loop_top = cs->code_len;
    bc_nest_push(cs, NEST_DO);
    BCNestEntry * ne = bc_nest_top(cs);
    if (ne) {
        ne->addr1 = loop_top;
        ne->addr2 = 0xFFFFFFFF;
    }

    if (source_keyword(&p, "WHILE")) {
        uint8_t type = source_parse_condition(fe, cs, &p);
        if (type == T_STR) bc_set_error(cs, "DO WHILE requires a numeric condition");
        if (ne) ne->addr2 = source_emit_jmp_placeholder(cs, OP_JZ);
    } else if (source_keyword(&p, "UNTIL")) {
        uint8_t type = source_parse_condition(fe, cs, &p);
        if (type == T_STR) bc_set_error(cs, "DO UNTIL requires a numeric condition");
        if (ne) ne->addr2 = source_emit_jmp_placeholder(cs, OP_JNZ);
    }

    *pp = p;
}

static void source_compile_loop(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    BCNestEntry * ne = bc_nest_find(cs, NEST_DO);
    if (!ne) ne = bc_nest_find(cs, NEST_WHILE);
    if (!ne) {
        bc_set_error(cs, "LOOP without matching DO or WHILE");
        return;
    }

    uint32_t loop_start = ne->addr1;
    int do_fast = fe->fast_next_loop;
    fe->fast_next_loop = 0;

    const char * p = *pp;
    source_skip_space(&p);

    /* CONTINUE DO jumps here, to the LOOP condition evaluation. */
    for (int i = 0; i < ne->continue_fixup_count; i++)
        source_patch_jmp_here(cs, ne->continue_fixups[i]);

    if (ne->type == NEST_WHILE) {
        bc_emit_byte(cs, OP_JMP);
        bc_emit_i16(cs, (int16_t)(ne->addr1 - (cs->code_len + 2)));
        source_patch_jmp_here(cs, ne->addr2);
        for (int i = 0; i < ne->exit_fixup_count; i++)
            source_patch_jmp_here(cs, ne->exit_fixups[i]);
        bc_nest_pop(cs);
        if (!cs->has_error) {
            if (!source_convert_fast_loop(cs, loop_start, cs->code_len) && !do_fast) {
                /* Auto-optimization failed — silently keep normal bytecode */
                cs->has_error = 0;
                cs->error_hard = 0;
                cs->error_msg[0] = '\0';
            }
        }
        *pp = p;
        return;
    }

    if (source_keyword(&p, "WHILE")) {
        uint8_t type = source_parse_condition(fe, cs, &p);
        if (type == T_STR) bc_set_error(cs, "LOOP WHILE requires a numeric condition");
        source_emit_rel_jump(cs, OP_JNZ, ne->addr1);
    } else if (source_keyword(&p, "UNTIL")) {
        uint8_t type = source_parse_condition(fe, cs, &p);
        if (type == T_STR) bc_set_error(cs, "LOOP UNTIL requires a numeric condition");
        source_emit_rel_jump(cs, OP_JZ, ne->addr1);
    } else {
        bc_emit_byte(cs, OP_JMP);
        bc_emit_i16(cs, (int16_t)(ne->addr1 - (cs->code_len + 2)));
    }

    if (ne->addr2 != 0xFFFFFFFF) source_patch_jmp_here(cs, ne->addr2);
    for (int i = 0; i < ne->exit_fixup_count; i++)
        source_patch_jmp_here(cs, ne->exit_fixups[i]);
    bc_nest_pop(cs);
    if (!cs->has_error) {
        if (!source_convert_fast_loop(cs, loop_start, cs->code_len) && !do_fast) {
            cs->has_error = 0;
            cs->error_hard = 0;
            cs->error_msg[0] = '\0';
        }
    }
    *pp = p;
}

static void source_compile_exit(BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    if (source_keyword(&p, "DO")) {
        BCNestEntry * ne = bc_nest_find(cs, NEST_DO);
        if (!ne) {
            bc_set_error(cs, "EXIT DO without matching DO");
            *pp = p;
            return;
        }
        uint32_t patch = source_emit_jmp_placeholder(cs, OP_JMP);
        if (ne->exit_fixup_count < 64) ne->exit_fixups[ne->exit_fixup_count++] = patch;
        *pp = p;
        return;
    }

    if (source_keyword(&p, "FOR")) {
        BCNestEntry * ne = bc_nest_find(cs, NEST_FOR);
        if (!ne) {
            bc_set_error(cs, "EXIT FOR without matching FOR");
            *pp = p;
            return;
        }
        bc_emit_byte(cs, OP_FOR_POP);
        uint32_t patch = source_emit_jmp_placeholder(cs, OP_JMP);
        if (ne->exit_fixup_count < 64) ne->exit_fixups[ne->exit_fixup_count++] = patch;
        *pp = p;
        return;
    }

    if (source_keyword(&p, "FUNCTION")) {
        BCNestEntry * ne = bc_nest_find(cs, NEST_FUNCTION);
        if (!ne) {
            bc_set_error(cs, "EXIT FUNCTION without matching FUNCTION");
            *pp = p;
            return;
        }
        bc_emit_load_var(cs, ne->var_slot, ne->var_type, 1);
        bc_emit_byte(cs, OP_LEAVE_FRAME);
        bc_emit_byte(cs, OP_RET_FUN);
        *pp = p;
        return;
    }

    if (source_keyword(&p, "SUB")) {
        BCNestEntry * ne = bc_nest_find(cs, NEST_SUB);
        if (!ne) {
            bc_set_error(cs, "EXIT SUB without matching SUB");
            *pp = p;
            return;
        }
        bc_emit_byte(cs, OP_LEAVE_FRAME);
        bc_emit_byte(cs, OP_RET_SUB);
        *pp = p;
        return;
    }

    /* Bare EXIT (no keyword): exit the innermost enclosing DO loop only.
     * Matches MMBasic interpreter behaviour — bare EXIT does NOT exit a
     * FOR loop (which requires explicit `Exit For`). */
    if (*p == '\0' || *p == '\'' || *p == ':') {
        BCNestEntry * ne = bc_nest_find(cs, NEST_DO);
        if (!ne) {
            bc_set_error(cs, "No DO loop is in effect");
            *pp = p;
            return;
        }
        uint32_t patch = source_emit_jmp_placeholder(cs, OP_JMP);
        if (ne->exit_fixup_count < 64)
            ne->exit_fixups[ne->exit_fixup_count++] = patch;
        *pp = p;
        return;
    }

    bc_set_error(cs, "Expected DO, FOR, FUNCTION or SUB after EXIT");
    *pp = p;
}

static void source_compile_continue(BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    BCNestEntry * ne;
    if (source_keyword(&p, "FOR")) {
        ne = bc_nest_find(cs, NEST_FOR);
        if (!ne) {
            bc_set_error(cs, "No FOR loop is in effect");
            *pp = p;
            return;
        }
    } else if (source_keyword(&p, "DO")) {
        ne = bc_nest_find(cs, NEST_DO);
        if (!ne) ne = bc_nest_find(cs, NEST_WHILE);
        if (!ne) {
            bc_set_error(cs, "No DO loop is in effect");
            *pp = p;
            return;
        }
    } else {
        bc_set_error(cs, "Expected FOR or DO after CONTINUE");
        *pp = p;
        return;
    }

    uint32_t patch = source_emit_jmp_placeholder(cs, OP_JMP);
    if (ne->continue_fixup_count < 32) ne->continue_fixups[ne->continue_fixup_count++] = patch;
    *pp = p;
}

static void source_compile_fastgfx(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    if (source_keyword(&p, "CREATE")) {
        source_emit_syscall_noaux(cs, BC_SYS_FASTGFX_CREATE, 0);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "CLOSE")) {
        source_emit_syscall_noaux(cs, BC_SYS_FASTGFX_CLOSE, 0);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "SWAP")) {
        source_emit_syscall_noaux(cs, BC_SYS_FASTGFX_SWAP, 0);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "SYNC")) {
        source_emit_syscall_noaux(cs, BC_SYS_FASTGFX_SYNC, 0);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "FPS")) {
        uint8_t type = source_parse_expression(fe, cs, &p);
        source_emit_int_conversion(cs, type);
        source_emit_syscall_noaux(cs, BC_SYS_FASTGFX_FPS, 1);
        *pp = p;
        return;
    }

    bc_set_error(cs, "Unsupported FASTGFX command");
    *pp = p;
}

static int source_parse_framebuffer_target(const char ** pp, char * target_out) {
    const char * p = *pp;
    source_skip_space(&p);
    if (*p == '"') {
        p++;
        if ((*p == 'N' || *p == 'n' || *p == 'F' || *p == 'f' || *p == 'L' || *p == 'l') &&
            p[1] == '"') {
            *target_out = (char)toupper((unsigned char)*p);
            p += 2;
            *pp = p;
            return 1;
        }
        return 0;
    }
    if (*p == 'N' || *p == 'n' || *p == 'F' || *p == 'f' || *p == 'L' || *p == 'l') {
        *target_out = (char)toupper((unsigned char)*p);
        p++;
        *pp = p;
        return 1;
    }
    return 0;
}

static int source_parse_framebuffer_merge_mode(const char ** pp, uint8_t * mode_out) {
    const char * p = *pp;
    source_skip_space(&p);
    if (*p == '"') {
        p++;
        if ((*p == 'A' || *p == 'a' || *p == 'B' || *p == 'b' || *p == 'R' || *p == 'r') &&
            p[1] == '"') {
            char mode = (char)toupper((unsigned char)*p);
            *mode_out = (mode == 'A') ? BC_FB_MERGE_MODE_A : (mode == 'B') ? BC_FB_MERGE_MODE_B
                                                                           : BC_FB_MERGE_MODE_R;
            p += 2;
            *pp = p;
            return 1;
        }
        return 0;
    }
    if (*p == 'A' || *p == 'a' || *p == 'B' || *p == 'b' || *p == 'R' || *p == 'r') {
        char mode = (char)toupper((unsigned char)*p);
        *mode_out = (mode == 'A') ? BC_FB_MERGE_MODE_A : (mode == 'B') ? BC_FB_MERGE_MODE_B
                                                                       : BC_FB_MERGE_MODE_R;
        p++;
        *pp = p;
        return 1;
    }
    return 0;
}

static void source_compile_framebuffer(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    uint8_t aux[4];
    source_skip_space(&p);

    if (source_keyword(&p, "CREATE")) {
        uint8_t create_flags = BC_FB_CREATE_NORMAL;
        source_skip_space(&p);
        if (source_keyword(&p, "FAST")) {
            create_flags = BC_FB_CREATE_FAST;
        }
        aux[0] = BC_FB_OP_CREATE;
        aux[1] = create_flags;
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, aux, 2);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "LAYER")) {
        source_skip_space(&p);
        if (source_keyword(&p, "TOP")) {
            bc_set_error(cs, "Unsupported FRAMEBUFFER LAYER TOP");
            *pp = p;
            return;
        }
        if (*p && *p != '\'') {
            uint8_t type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, type);
            aux[0] = BC_FB_OP_LAYER;
            aux[1] = 1;
            source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 1, aux, 2);
        } else {
            aux[0] = BC_FB_OP_LAYER;
            aux[1] = 0;
            source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, aux, 2);
        }
        *pp = p;
        return;
    }
    if (source_keyword(&p, "WRITE")) {
        char target = 0;
        if (!source_parse_framebuffer_target(&p, &target)) {
            bc_set_error(cs, "Unsupported FRAMEBUFFER WRITE target");
            *pp = p;
            return;
        }
        aux[0] = BC_FB_OP_WRITE;
        aux[1] = (uint8_t)target;
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, aux, 2);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "CLOSE")) {
        char target = BC_FB_TARGET_DEFAULT;
        source_parse_framebuffer_target(&p, &target);
        aux[0] = BC_FB_OP_CLOSE;
        aux[1] = (uint8_t)target;
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, aux, 2);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "MERGE")) {
        int argc = 0;
        uint8_t mode = BC_FB_MERGE_MODE_NOW;
        int has_colour = 0;
        int has_rate = 0;

        source_skip_space(&p);
        if (*p && *p != '\'') {
            uint8_t type = source_parse_expression(fe, cs, &p);
            source_emit_int_conversion(cs, type);
            argc++;
            has_colour = 1;
            source_skip_space(&p);
            if (*p == ',') {
                p++;
                if (!source_parse_framebuffer_merge_mode(&p, &mode)) {
                    bc_set_error(cs, "Unsupported FRAMEBUFFER MERGE mode");
                    *pp = p;
                    return;
                }
                source_skip_space(&p);
                if (*p == ',') {
                    p++;
                    {
                        uint8_t type2 = source_parse_expression(fe, cs, &p);
                        source_emit_int_conversion(cs, type2);
                        argc++;
                        has_rate = 1;
                    }
                }
            }
        }

        aux[0] = BC_FB_OP_MERGE;
        aux[1] = mode;
        aux[2] = (uint8_t)has_colour;
        aux[3] = (uint8_t)has_rate;
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, (uint8_t)argc, aux, 4);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "SYNC")) {
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, (uint8_t[]){BC_FB_OP_SYNC}, 1);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "WAIT")) {
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, (uint8_t[]){BC_FB_OP_WAIT}, 1);
        *pp = p;
        return;
    }
    if (source_keyword(&p, "COPY")) {
        char from = 0;
        char to = 0;
        uint8_t background = 0;

        if (!source_parse_framebuffer_target(&p, &from)) {
            bc_set_error(cs, "Unsupported FRAMEBUFFER COPY source");
            *pp = p;
            return;
        }
        source_skip_space(&p);
        if (*p != ',') {
            bc_set_error(cs, "Expected ','");
            *pp = p;
            return;
        }
        p++;
        if (!source_parse_framebuffer_target(&p, &to)) {
            bc_set_error(cs, "Unsupported FRAMEBUFFER COPY destination");
            *pp = p;
            return;
        }
        source_skip_space(&p);
        if (*p == ',') {
            p++;
            source_skip_space(&p);
            if (*p == '"') {
                p++;
                if ((*p == 'B' || *p == 'b') && p[1] == '"') {
                    background = 1;
                    p += 2;
                } else {
                    bc_set_error(cs, "Unsupported FRAMEBUFFER COPY mode");
                    *pp = p;
                    return;
                }
            } else if (*p == 'B' || *p == 'b') {
                background = 1;
                p++;
            } else {
                bc_set_error(cs, "Unsupported FRAMEBUFFER COPY mode");
                *pp = p;
                return;
            }
        }
        aux[0] = BC_FB_OP_COPY;
        aux[1] = (uint8_t)from;
        aux[2] = (uint8_t)to;
        aux[3] = background;
        source_emit_syscall(cs, BC_SYS_GFX_FRAMEBUFFER, 0, aux, 4);
        *pp = p;
        return;
    }

    bc_set_error(cs, "Unsupported FRAMEBUFFER command");
    *pp = p;
}

/* PLAY intentionally has no native compile path. It falls through to
 * the OP_BRIDGE_CMD fallback at the bottom of source_compile_statement,
 * so both the interpreter and the VM land in Audio.c's cmd_play — one
 * subcommand-parsing implementation shared across paths. */

static void source_compile_pwm(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);

    if (source_keyword(&p, "SYNC")) {
        uint16_t present = 0;
        for (int i = 0; i < 12; i++) {
            source_skip_space(&p);
            if (*p != ',' && *p != '\0' && *p != '\'') {
                uint8_t type = source_parse_expression(fe, cs, &p);
                source_emit_float_conversion(cs, type);
                present |= (uint16_t)(1u << i);
            }
            source_skip_space(&p);
            if (*p == ',') {
                p++;
                continue;
            }
            break;
        }
        {
            uint8_t aux[2] = {(uint8_t)(present & 0xFF), (uint8_t)(present >> 8)};
            source_emit_syscall(cs, BC_SYS_PWM_SYNC, (uint8_t)__builtin_popcount((unsigned)present), aux, 2);
        }
        *pp = p;
        return;
    }

    {
        uint8_t type = source_parse_expression(fe, cs, &p);
        uint8_t present = 0;
        source_emit_int_conversion(cs, type);
        if (!source_expect_char(cs, &p, ',', "Expected comma in PWM")) {
            *pp = p;
            return;
        }
        source_skip_space(&p);
        if (source_keyword(&p, "OFF")) {
            source_emit_syscall_noaux(cs, BC_SYS_PWM_OFF, 1);
            *pp = p;
            return;
        }

        type = source_parse_expression(fe, cs, &p);
        source_emit_float_conversion(cs, type);
        if (!source_expect_char(cs, &p, ',', "Expected duty cycle after PWM frequency")) {
            *pp = p;
            return;
        }
        for (int slot = 0; slot < 4; slot++) {
            source_skip_space(&p);
            if (*p != ',' && *p != '\0' && *p != '\'') {
                type = source_parse_expression(fe, cs, &p);
                if (slot < 2)
                    source_emit_float_conversion(cs, type);
                else
                    source_emit_int_conversion(cs, type);
                present |= (uint8_t)(1u << slot);
            }
            source_skip_space(&p);
            if (slot == 3 || *p != ',')
                break;
            p++;
        }
        source_emit_syscall(cs, BC_SYS_PWM_CONFIG, (uint8_t)(2 + ((present & 0x01) ? 1 : 0) + ((present & 0x02) ? 1 : 0) + ((present & 0x04) ? 1 : 0) + ((present & 0x08) ? 1 : 0)),
                            &present, 1);
        *pp = p;
    }
}

static void source_compile_servo(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    uint8_t present = 0;
    uint8_t type = source_parse_expression(fe, cs, &p);
    source_emit_int_conversion(cs, type);
    if (!source_expect_char(cs, &p, ',', "Expected comma in SERVO")) {
        *pp = p;
        return;
    }
    source_skip_space(&p);
    if (source_keyword(&p, "OFF")) {
        source_emit_syscall_noaux(cs, BC_SYS_PWM_OFF, 1);
        *pp = p;
        return;
    }
    for (int slot = 0; slot < 2; slot++) {
        source_skip_space(&p);
        if (*p != ',' && *p != '\0' && *p != '\'') {
            type = source_parse_expression(fe, cs, &p);
            source_emit_float_conversion(cs, type);
            present |= (uint8_t)(1u << slot);
        }
        source_skip_space(&p);
        if (slot == 1 || *p != ',')
            break;
        p++;
    }
    source_emit_syscall(cs, BC_SYS_SERVO, (uint8_t)(1 + ((present & 0x01) ? 1 : 0) + ((present & 0x02) ? 1 : 0)),
                        &present, 1);
    *pp = p;
}

static void source_compile_setpin(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    int mode = 0;
    int option = VM_PIN_OPT_NONE;

    source_compile_pin_operand(fe, cs, &p);
    if (cs->has_error) {
        *pp = p;
        return;
    }
    if (!source_expect_char(cs, &p, ',', "Expected comma in SETPIN")) {
        *pp = p;
        return;
    }
    if (!source_parse_setpin_mode(&p, &mode)) {
        bc_set_error(cs, "Unsupported SETPIN mode");
        *pp = p;
        return;
    }

    source_skip_space(&p);
    if (*p == ',') {
        p++;
        source_skip_space(&p);
        if (source_keyword(&p, "PULLUP")) {
            option = VM_PIN_OPT_PULLUP;
        } else if (source_keyword(&p, "PULLDOWN")) {
            option = VM_PIN_OPT_PULLDOWN;
        } else {
            bc_set_error(cs, "Unsupported SETPIN option");
            *pp = p;
            return;
        }
    }

    {
        uint8_t aux[4];
        aux[0] = (uint8_t)(mode & 0xFF);
        aux[1] = (uint8_t)(((uint16_t)mode >> 8) & 0xFF);
        aux[2] = (uint8_t)(option & 0xFF);
        aux[3] = (uint8_t)(((uint16_t)option >> 8) & 0xFF);
        source_emit_syscall(cs, BC_SYS_SETPIN, 1, aux, 4);
    }
    *pp = p;
}

/* FILES intentionally has no native compile path. It falls through to
 * the OP_BRIDGE_CMD fallback at the bottom of source_compile_statement,
 * so both the interpreter and the VM land in FileIO.c's cmd_files —
 * one formatted-listing implementation shared across paths. */

static void source_compile_line_input(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    int fnbr = 0;
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t vtype = 0;
    int is_local = 0;
    uint16_t slot;
    (void)fe;

    if (!source_parse_file_number(cs, &p, &fnbr)) {
        *pp = p;
        return;
    }
    if (!source_expect_char(cs, &p, ',', "Expected comma in LINE INPUT")) {
        *pp = p;
        return;
    }
    if (!source_parse_varname(&p, name, &name_len, &vtype)) {
        bc_set_error(cs, "Expected string variable in LINE INPUT");
        *pp = p;
        return;
    }
    if (vtype == 0) vtype = source_default_var_type(cs, name, name_len);
    if (vtype != T_STR) {
        bc_set_error(cs, "LINE INPUT requires string variable");
        *pp = p;
        return;
    }
    source_skip_space(&p);
    if (*p == '(') {
        bc_set_error(cs, "Unsupported LINE INPUT array target");
        *pp = p;
        return;
    }

    slot = source_resolve_var(cs, name, name_len, vtype, 1, &is_local);
    {
        uint8_t aux[5] = {(uint8_t)is_local,
                          (uint8_t)(slot & 0xFF), (uint8_t)(slot >> 8),
                          (uint8_t)(fnbr & 0xFF), (uint8_t)(fnbr >> 8)};
        source_emit_syscall(cs, BC_SYS_FILE_LINE_INPUT, 0, aux, 5);
    }
    *pp = p;
}

typedef struct {
    int present;
    uint8_t kind;
    uint8_t type;
    uint16_t slot;
} SourceGfxArg;

static int source_compile_expr_slice(BCSourceFrontend * fe, BCCompiler * cs,
                                     const char * start, const char * end,
                                     uint8_t * type_out) {
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (end <= start) return 0;
    if ((size_t)(end - start) > STRINGSIZE) {
        bc_set_error(cs, "Expression too long");
        return -1;
    }

    char expr[STRINGSIZE + 1];
    memcpy(expr, start, (size_t)(end - start));
    expr[end - start] = '\0';
    const char * p = expr;
    *type_out = source_parse_expression(fe, cs, &p);
    source_statement_end(cs, p);
    return cs->has_error ? -1 : 1;
}

static int source_compile_text_just_literal(BCCompiler * cs, const char * start, const char * end) {
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (end <= start || (size_t)(end - start) >= STRINGSIZE) return 0;
    for (const char * p = start; p < end; p++) {
        if (!isalpha((unsigned char)*p) && *p != ' ') return 0;
    }
    uint16_t idx = bc_add_constant_string(cs, (const uint8_t *)start, (int)(end - start));
    bc_emit_byte(cs, OP_PUSH_STR);
    bc_emit_u16(cs, idx);
    return 1;
}

static int source_try_parse_gfx_array_ref(BCCompiler * cs, SourceGfxArg * arg,
                                          const char * cmd_name,
                                          const char * start, const char * end) {
    char name[MAXVARLEN + 1];
    int name_len = 0;
    uint8_t type_hint = 0;
    uint8_t type = 0;
    uint16_t slot = 0xFFFF;
    int is_local = 0;
    int symbol_is_array = 0;

    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (start >= end || !isnamestart((unsigned char)*start)) return 0;

    const char * p = start;
    if (!source_parse_varname(&p, name, &name_len, &type_hint)) return 0;
    source_skip_space(&p);
    if (p < end) {
        if (*p != '(') return 0;
        p++;
        source_skip_space(&p);
        if (p >= end || *p != ')') return 0;
        p++;
        source_skip_space(&p);
        if (p != end) return 0;
    }

    if (cs->current_subfun >= 0) {
        int loc = bc_find_local(cs, name, name_len);
        if (loc >= 0) {
            slot = (uint16_t)loc;
            type = cs->locals[loc].type;
            symbol_is_array = cs->locals[loc].is_array;
            is_local = 1;
        }
    }

    if (!is_local) {
        slot = bc_find_slot(cs, name, name_len);
        if (slot == 0xFFFF) {
            if (type_hint == 0) return 0;
            slot = bc_add_slot(cs, name, name_len, type_hint, 1);
            if (slot == 0xFFFF) return -1;
        }
        type = cs->slots[slot].type;
        symbol_is_array = cs->slots[slot].is_array;
    }

    if (!symbol_is_array) return 0;
    if ((type & (T_INT | T_NBR)) == 0 || (type & T_STR)) {
        bc_set_error(cs, "%s requires numeric array arguments", cmd_name);
        return -1;
    }

    arg->present = 1;
    arg->slot = slot;
    arg->type = type;
    if (is_local)
        arg->kind = (type == T_INT) ? BC_BOX_ARG_LOCAL_ARR_I : BC_BOX_ARG_LOCAL_ARR_F;
    else
        arg->kind = (type == T_INT) ? BC_BOX_ARG_GLOBAL_ARR_I : BC_BOX_ARG_GLOBAL_ARR_F;
    return 1;
}

static void source_emit_syscall(BCCompiler * cs, uint16_t sysid, uint8_t argc,
                                const uint8_t * aux, uint8_t auxlen) {
    bc_emit_byte(cs, OP_SYSCALL);
    bc_emit_u16(cs, sysid);
    bc_emit_byte(cs, argc);
    bc_emit_byte(cs, auxlen);
    for (uint8_t i = 0; i < auxlen; i++) {
        bc_emit_byte(cs, aux[i]);
    }
}

static void source_emit_syscall_noaux(BCCompiler * cs, uint16_t sysid, uint8_t argc) {
    source_emit_syscall(cs, sysid, argc, NULL, 0);
}

static uint8_t source_gfx_stack_argc(int max_args, SourceGfxArg * args) {
    uint8_t argc = 0;
    for (int i = 0; i < max_args; i++) {
        if (args[i].kind == BC_BOX_ARG_STACK) argc++;
    }
    return argc;
}

static void source_emit_gfx_native(BCCompiler * cs, uint16_t sysid, int max_args,
                                   int field_count, SourceGfxArg * args) {
    uint8_t argc = source_gfx_stack_argc(max_args, args);
    uint8_t aux[1 + BC_TEXT_ARG_COUNT * 3];
    int auxlen = 0;

    aux[auxlen++] = (uint8_t)field_count;
    for (int i = 0; i < max_args; i++) {
        aux[auxlen++] = args[i].kind;
        if (args[i].kind == BC_BOX_ARG_GLOBAL_ARR_I ||
            args[i].kind == BC_BOX_ARG_GLOBAL_ARR_F ||
            args[i].kind == BC_BOX_ARG_LOCAL_ARR_I ||
            args[i].kind == BC_BOX_ARG_LOCAL_ARR_F) {
            aux[auxlen++] = (uint8_t)(args[i].slot & 0xFF);
            aux[auxlen++] = (uint8_t)(args[i].slot >> 8);
        }
    }
    source_emit_syscall(cs, sysid, argc, aux, (uint8_t)auxlen);
}

static void source_compile_gfx_args(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                    const char * cmd_name, uint16_t sysid,
                                    int min_args, int max_args, int text_mode) {
    SourceGfxArg args[BC_TEXT_ARG_COUNT];
    const char * p = *pp;
    int field_count = 0;
    int idx = 0;

    memset(args, 0, sizeof(args));
    for (int i = 0; i < BC_TEXT_ARG_COUNT; i++) args[i].kind = BC_BOX_ARG_EMPTY;

    while (idx < max_args) {
        source_skip_space(&p);
        const char * start = p;
        int in_string = 0;
        int depth = 0;
        while (*p) {
            if (*p == '"')
                in_string = !in_string;
            else if (!in_string && *p == '(')
                depth++;
            else if (!in_string && *p == ')')
                depth--;
            else if (!in_string && depth == 0 && (*p == ',' || *p == '\''))
                break;
            p++;
        }
        const char * end = p;

        uint8_t type = 0;
        int present = 0;
        int array_rc = source_try_parse_gfx_array_ref(cs, &args[idx], cmd_name, start, end);
        if (array_rc < 0) return;
        if (array_rc > 0) {
            present = 1;
            type = args[idx].type;
        }
        if (text_mode && idx == 3) {
            int literal = source_compile_text_just_literal(cs, start, end);
            if (literal < 0) return;
            if (literal > 0) {
                present = 1;
                type = T_STR;
            }
        }
        if (!present) {
            SourceShadowMark shadow;
            source_shadow_mark(cs, start, &shadow);
            int rc = source_compile_expr_slice(fe, cs, start, end, &type);
            if (rc < 0) return;
            present = rc > 0;
            if (present) type = source_shadow_value(fe, cs, &shadow, end, type, type);
        }

        if (present) {
            int wants_string = text_mode && (idx == 2 || idx == 3);
            int wants_numeric = !wants_string;
            if (wants_string && type != T_STR) {
                bc_set_error(cs, "%s requires string arguments", cmd_name);
                return;
            }
            if (wants_numeric && (((type & (T_INT | T_NBR)) == 0) || (type & T_STR))) {
                bc_set_error(cs, "%s requires numeric arguments", cmd_name);
                return;
            }
            args[idx].present = 1;
            if (args[idx].kind == BC_BOX_ARG_EMPTY) args[idx].kind = BC_BOX_ARG_STACK;
            args[idx].type = type;
        }
        field_count = idx + 1;
        idx++;

        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }

    if (field_count < min_args || field_count > max_args) {
        bc_set_error(cs, "Invalid %s argument count", cmd_name);
        *pp = p;
        return;
    }
    source_emit_gfx_native(cs, sysid, max_args, field_count, args);
    *pp = p;
}

static void source_compile_polygon(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    SourceGfxArg args[BC_POLYGON_ARG_COUNT];
    const char * p = *pp;
    int field_count = 0;

    memset(args, 0, sizeof(args));
    for (int i = 0; i < BC_POLYGON_ARG_COUNT; i++) args[i].kind = BC_BOX_ARG_EMPTY;

    for (int idx = 0; idx < BC_POLYGON_ARG_COUNT; idx++) {
        source_skip_space(&p);
        const char * start = p;
        int in_string = 0;
        int depth = 0;
        while (*p) {
            if (*p == '"')
                in_string = !in_string;
            else if (!in_string && *p == '(')
                depth++;
            else if (!in_string && *p == ')')
                depth--;
            else if (!in_string && depth == 0 && (*p == ',' || *p == '\''))
                break;
            p++;
        }
        const char * end = p;
        uint8_t type = 0;
        int present = 0;
        int array_rc = source_try_parse_gfx_array_ref(cs, &args[idx], "POLYGON", start, end);
        if (array_rc < 0) return;
        if (idx == 1 || idx == 2) {
            if (array_rc <= 0) {
                bc_set_error(cs, "POLYGON requires numeric array arguments");
                return;
            }
            present = 1;
            type = args[idx].type;
        } else if (array_rc > 0) {
            present = 1;
            type = args[idx].type;
        } else {
            int rc = source_compile_expr_slice(fe, cs, start, end, &type);
            if (rc < 0) return;
            present = rc > 0;
        }

        if (!present) {
            if (idx < 3) {
                bc_set_error(cs, "Argument count");
                return;
            }
            break;
        }
        if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR)) {
            bc_set_error(cs, "POLYGON requires numeric arguments");
            return;
        }
        args[idx].present = 1;
        if (args[idx].kind == BC_BOX_ARG_EMPTY) args[idx].kind = BC_BOX_ARG_STACK;
        args[idx].type = type;
        field_count = idx + 1;

        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }

    if (field_count < 3 || field_count > BC_POLYGON_ARG_COUNT) {
        bc_set_error(cs, "Argument count");
        *pp = p;
        return;
    }
    source_emit_gfx_native(cs, BC_SYS_GFX_POLYGON, BC_POLYGON_ARG_COUNT, field_count, args);
    *pp = p;
}

static void source_compile_cls(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    int has_arg = 0;
    if (*p && *p != '\'') {
        uint8_t type = source_parse_expression(fe, cs, &p);
        if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR))
            bc_set_error(cs, "CLS requires numeric arguments");
        has_arg = 1;
    }
    {
        uint8_t aux = (uint8_t)has_arg;
        source_emit_syscall(cs, BC_SYS_GFX_CLS, (uint8_t)has_arg, &aux, 1);
    }
    *pp = p;
}

static void source_compile_select_case(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    source_skip_space(&p);
    if (!source_keyword(&p, "CASE")) {
        bc_set_error(cs, "Expected CASE after SELECT");
        *pp = p;
        return;
    }
    uint8_t type = source_parse_expression_bridged(fe, cs, &p, NULL, 0);
    uint16_t slot = source_alloc_hidden_slot(cs, type);
    source_emit_store_converted(cs, slot, type, type, 0);

    bc_nest_push(cs, NEST_SELECT);
    BCNestEntry * ne = bc_nest_top(cs);
    if (ne) {
        ne->select_slot = slot;
        ne->select_type = type;
        ne->addr1 = 0xFFFFFFFF;
    }
    *pp = p;
}

static void source_compile_case(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    BCNestEntry * ne = bc_nest_find(cs, NEST_SELECT);
    if (!ne) {
        bc_set_error(cs, "CASE without matching SELECT CASE");
        return;
    }

    if (ne->addr1 != 0xFFFFFFFF) {
        uint32_t end_jmp = source_emit_jmp_placeholder(cs, OP_JMP);
        if (ne->case_end_count < 32) ne->case_end_fixups[ne->case_end_count++] = end_jmp;
        source_patch_jmp_here(cs, ne->addr1);
        ne->addr1 = 0xFFFFFFFF;
    }

    const char * p = *pp;
    source_skip_space(&p);
    if (source_keyword(&p, "ELSE")) {
        ne->has_else = 1;
        *pp = p;
        return;
    }

    uint32_t body_patches[32];
    int body_patch_count = 0;
    while (!cs->has_error) {
        source_skip_space(&p);

        /* `CASE IS <relop> expr` — relational test against the select value. */
        if (source_keyword(&p, "IS")) {
            char op;
            source_skip_space(&p);
            if (!source_match_compare(&p, &op)) {
                bc_set_error(cs, "Expected comparison operator after IS");
                break;
            }
            bc_emit_load_var(cs, ne->select_slot, ne->select_type, 0);
            uint32_t is_start = cs->code_len;
            uint8_t is_rhs = source_parse_expression(fe, cs, &p);
            source_emit_compare(cs, ne->select_type, is_rhs, is_start, op);
            if (body_patch_count < 32)
                body_patches[body_patch_count++] = source_emit_jmp_placeholder(cs, OP_JNZ);
            source_skip_space(&p);
            if (*p != ',') break;
            p++;
            continue;
        }

        bc_emit_load_var(cs, ne->select_slot, ne->select_type, 0);
        uint32_t right_start = cs->code_len;
        uint8_t rhs = source_parse_expression(fe, cs, &p);
        source_skip_space(&p);
        if (source_keyword(&p, "TO")) {
            source_emit_compare(cs, ne->select_type, rhs, right_start, 'g');
            uint32_t low_fail = source_emit_jmp_placeholder(cs, OP_JZ);

            bc_emit_load_var(cs, ne->select_slot, ne->select_type, 0);
            uint32_t high_start = cs->code_len;
            uint8_t high = source_parse_expression(fe, cs, &p);
            source_emit_compare(cs, ne->select_type, high, high_start, 'l');
            if (body_patch_count < 32)
                body_patches[body_patch_count++] = source_emit_jmp_placeholder(cs, OP_JNZ);
            source_patch_jmp_here(cs, low_fail);
        } else {
            source_emit_compare(cs, ne->select_type, rhs, right_start, '=');
            if (body_patch_count < 32)
                body_patches[body_patch_count++] = source_emit_jmp_placeholder(cs, OP_JNZ);
        }

        source_skip_space(&p);
        if (*p != ',') break;
        p++;
    }

    ne->addr1 = source_emit_jmp_placeholder(cs, OP_JMP);
    for (int i = 0; i < body_patch_count; i++)
        source_patch_jmp_here(cs, body_patches[i]);
    *pp = p;
}

static void source_compile_end_select(BCCompiler * cs) {
    BCNestEntry * ne = bc_nest_find(cs, NEST_SELECT);
    if (!ne) {
        bc_set_error(cs, "END SELECT without matching SELECT CASE");
        return;
    }
    if (ne->addr1 != 0xFFFFFFFF) source_patch_jmp_here(cs, ne->addr1);
    for (int i = 0; i < ne->case_end_count; i++)
        source_patch_jmp_here(cs, ne->case_end_fixups[i]);
    bc_nest_pop(cs);
}

static const char * source_find_keyword_outside_string(const char * p, const char * kw) {
    const char * base = p;
    int in_string = 0;
    size_t len = strlen(kw);
    for (; *p; p++) {
        if (*p == '"') {
            in_string = !in_string;
            continue;
        }
        if (in_string) continue;
        if (strncasecmp(p, kw, len) == 0 &&
            (p == base || !isnamechar((unsigned char)p[-1])) &&
            !isnamechar((unsigned char)p[len])) {
            return p;
        }
    }
    return NULL;
}

/* Point the last statement marker's `next` at the code about to be emitted. */
static void source_link_stmt(BCCompiler * cs) {
    if (cs->stmt_link == BC_NO_STMT_LINK) return;
    uint32_t dist = cs->code_len - (cs->stmt_link + 2);
    if (dist >= BC_STMT_NO_NEXT) dist = BC_STMT_NO_NEXT;
    cs->code[cs->stmt_link] = (uint8_t)(dist & 0xFF);
    cs->code[cs->stmt_link + 1] = (uint8_t)(dist >> 8);
    cs->stmt_link = BC_NO_STMT_LINK;
}

/* A line's marker: OP_LINE_N, linked to the next statement, when the
 * program can set ON ERROR SKIP/IGNORE; OP_LINE otherwise. */
static void source_emit_line_marker(BCCompiler * cs, int line_no) {
    if (!cs->stmt_markers) {
        bc_emit_byte(cs, OP_LINE);
        bc_emit_u16(cs, (uint16_t)line_no);
        return;
    }
    source_link_stmt(cs);
    bc_emit_byte(cs, OP_LINE_N);
    bc_emit_u16(cs, (uint16_t)line_no);
    cs->stmt_link = cs->code_len;
    bc_emit_u16(cs, BC_STMT_NO_NEXT);
}

/* Does the program need the OP_LINE_N / OP_STMT markers? It does if it can
 * set ON ERROR SKIP or IGNORE or turn TRACE on: if it says so, or if it runs
 * EXECUTE (whose text may). Words in strings and comments don't count. */
static int source_program_needs_line_markers(const char * src) {
    char prev2[8] = "", prev[8] = "";
    const char * p = src;
    while (*p) {
        if (*p == '"') {
            p++;
            while (*p && *p != '"' && *p != '\n') p++;
            if (*p == '"') p++;
            continue;
        }
        if (*p == '\'') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            char word[8];
            int n = 0, too_long = 0; /* a longer word is none of the keywords */
            while (isnamechar((unsigned char)*p) || *p == '$' || *p == '%' || *p == '!') {
                if (n < (int)sizeof(word) - 1)
                    word[n++] = (char)toupper((unsigned char)*p);
                else
                    too_long = 1;
                p++;
            }
            word[too_long ? 0 : n] = 0;
            if (strcmp(word, "REM") == 0) {
                while (*p && *p != '\n') p++;
                continue;
            }
            if (strcmp(word, "EXECUTE") == 0 || strcmp(word, "TRACE") == 0) return 1;
            if (strcmp(prev2, "ON") == 0 && strcmp(prev, "ERROR") == 0 &&
                (strcmp(word, "SKIP") == 0 || strcmp(word, "IGNORE") == 0))
                return 1;
            strcpy(prev2, prev);
            strcpy(prev, word);
            continue;
        }
        if (*p == '\n' || *p == ':') prev2[0] = prev[0] = 0;
        p++;
    }
    return 0;
}

/* OP_STMT: the start of a statement that follows a `:` */
static void source_emit_stmt_marker(BCCompiler * cs) {
    if (!cs->stmt_markers) return;
    source_link_stmt(cs);
    bc_emit_byte(cs, OP_STMT);
    cs->stmt_link = cs->code_len;
    bc_emit_u16(cs, BC_STMT_NO_NEXT);
}

/* A `:`-separated list of statements. The interpreter counts the first one
 * as a statement of its own for ON ERROR SKIP when count_first is set (a
 * single-line IF's THEN statement without an ELSE, and its ELSE statement). */
/* What a statement's compile adds to the compiler, to take it back. Every
 * table a plain statement writes to is appended to. */
typedef struct {
    uint32_t code_len, const_pool_len, stmt_link, cmp_end;
    uint16_t const_count, slot_count, next_hidden_slot, subfun_count, fixup_count, linemap_count;
    uint16_t labelmap_count, local_count, local_meta_count, data_count, bsite_pending_count;
    uint16_t bridges;
    int nest_depth;
    char why[sizeof(source_bridge_why)];
    const char * rhs_start;
    uint8_t rhs_type;
    int ctrlval_hint;
} SourceCheckpoint;

static void source_checkpoint(const BCCompiler * cs, SourceCheckpoint * ck) {
    ck->code_len = cs->code_len;
    ck->cmp_end = cs->cmp_end;
    ck->const_pool_len = cs->const_pool_len;
    ck->stmt_link = cs->stmt_link;
    ck->const_count = cs->const_count;
    ck->slot_count = cs->slot_count;
    ck->next_hidden_slot = cs->next_hidden_slot;
    ck->subfun_count = cs->subfun_count;
    ck->fixup_count = cs->fixup_count;
    ck->linemap_count = cs->linemap_count;
    ck->labelmap_count = cs->labelmap_count;
    ck->local_count = cs->local_count;
    ck->local_meta_count = cs->local_meta_count;
    ck->data_count = cs->data_count;
    ck->bsite_pending_count = cs->bsite_pending_count;
    ck->bridges = cs->bridges;
    ck->nest_depth = cs->nest_depth;
    memcpy(ck->why, source_bridge_why, sizeof(ck->why));
    ck->rhs_start = source_rhs_start;
    ck->rhs_type = source_rhs_type;
    ck->ctrlval_hint = source_ctrlval_numeric_hint;
}

static void source_rollback(BCCompiler * cs, const SourceCheckpoint * ck) {
    cs->code_len = ck->code_len;
    cs->cmp_end = ck->cmp_end;
    cs->const_pool_len = ck->const_pool_len;
    cs->stmt_link = ck->stmt_link;
    cs->const_count = ck->const_count;
    cs->slot_count = ck->slot_count;
    cs->next_hidden_slot = ck->next_hidden_slot;
    cs->subfun_count = ck->subfun_count;
    cs->fixup_count = ck->fixup_count;
    cs->linemap_count = ck->linemap_count;
    cs->labelmap_count = ck->labelmap_count;
    cs->local_count = ck->local_count;
    cs->local_meta_count = ck->local_meta_count;
    cs->data_count = ck->data_count;
    cs->bsite_pending_count = ck->bsite_pending_count;
    cs->bridges = ck->bridges;
    cs->nest_depth = ck->nest_depth;
    memcpy(source_bridge_why, ck->why, sizeof(source_bridge_why));
    source_rhs_start = ck->rhs_start;
    source_rhs_type = ck->rhs_type;
    source_ctrlval_numeric_hint = ck->ctrlval_hint;
    cs->has_error = 0;
    cs->error_hard = 0;
    cs->error_msg[0] = '\0';
}

static int source_stmt_starts_with(const char * stmt, const char * const * words, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const char * p = stmt;
        source_skip_space(&p);
        if (source_keyword(&p, words[i])) return 1;
    }
    return 0;
}

/* A statement that changes where the program goes on (C10): a bridged one
 * could not, so it is always compiled, and one holding a statement that is
 * bridged is compiled around it. */
static int source_stmt_is_control(const char * stmt) {
    static const char * const control[] = {"IF", "ELSEIF", "ELSE", "ENDIF", "END", "FOR", "NEXT",
                                           "DO", "LOOP", "WHILE", "WEND", "EXIT", "SELECT", "CASE",
                                           "GOTO", "GOSUB", "RETURN", "IRETURN", "ON", "CONTINUE"};
    return source_stmt_starts_with(stmt, control, sizeof(control) / sizeof(control[0]));
}

/* Statements that are always compiled: control flow, declarations, and the
 * ones whose state the VM keeps (DATA, READ, RESTORE, RUN, CHAIN, STOP). An
 * error in one of them is the program's. */
static int source_stmt_may_bridge(const BCSourceFrontend * fe, const char * stmt) {
    static const char * const native[] = {"SUB", "FUNCTION", "CSUB", "DEFINEFONT", "DIM",
                                          "LOCAL", "STATIC", "CONST", "TYPE", "ERASE", "DATA",
                                          "READ", "RESTORE", "RUN", "CHAIN", "STOP", "OPTION"};
    if (fe->in_type_block || fe->asm_active) return 0;
    if (source_stmt_is_control(stmt)) return 0;
    if (source_stmt_starts_with(stmt, native, sizeof(native) / sizeof(native[0]))) return 0;
    int in_str = 0;
    for (const char * q = stmt; *q; q++) {
        if (*q == '"') in_str = !in_str;
        if (!in_str && *q == ':') return 0; /* more than one statement */
    }
    return 1;
}

/* Compile one statement. One the compiler cannot compile, for a reason the
 * interpreter only finds when the statement runs (a form the compiler does
 * not know, a type error), is run by the interpreter instead: a statement
 * that never runs does not stop the program. */
/* A statement compiled with a bridge in it of its own (not only in a
 * statement inside it, as in a single-line IF): counted, and reported. */
static void source_note_bridged_stmt(BCCompiler * cs) {
    const char * why = source_bridge_why[0] ? source_bridge_why : "bridged";
    cs->stmt_bridged++;
    if (!cs->bridge_line) {
        cs->bridge_line = cs->current_line;
        snprintf(cs->bridge_why, sizeof(cs->bridge_why), "%s", why);
    }
    if (bc_debug_hooks && bc_debug_hooks->report_bridge) bc_debug_hooks->report_bridge(cs->current_line, why);
}

static void source_compile_stmt_or_bridge(BCSourceFrontend * fe, BCCompiler * cs, const char * stmt) {
    if (cs->has_error || !source_stmt_may_bridge(fe, stmt)) {
        source_compile_statement(fe, cs, stmt);
        return;
    }
    SourceCheckpoint ck;
    source_checkpoint(cs, &ck);
    source_compile_statement(fe, cs, stmt);
    if (!cs->has_error || cs->error_hard) return;

    char error_msg[sizeof(cs->error_msg)];
    const int error_line = cs->error_line;
    memcpy(error_msg, cs->error_msg, sizeof(error_msg));
    source_rollback(cs, &ck);
    source_bridge_because(error_msg, strlen(error_msg));
    char msg[MAXERRMSG];
    if (!source_try_bridge_stmt(cs, stmt, msg, sizeof(msg))) {
        source_rollback(cs, &ck);
        cs->has_error = 1;
        cs->error_line = error_line;
        memcpy(cs->error_msg, error_msg, sizeof(error_msg));
    }
}

/* Compile one statement. One the compiler cannot compile, for a reason the
 * interpreter only finds when the statement runs (a form the compiler does
 * not know, a type error), is run by the interpreter instead: a statement
 * that never runs does not stop the program. */
static void source_compile_stmt(BCSourceFrontend * fe, BCCompiler * cs, const char * stmt) {
    char saved_why[sizeof(source_bridge_why)];
    memcpy(saved_why, source_bridge_why, sizeof(saved_why));
    source_bridge_why[0] = 0;
    const uint16_t bridges = cs->bridges, bridged = cs->stmt_bridged;
    source_compile_stmt_or_bridge(fe, cs, stmt);
    if (!cs->has_error) {
        cs->stmt_count++;
        if (cs->bridges != bridges && cs->stmt_bridged == bridged) source_note_bridged_stmt(cs);
    }
    memcpy(source_bridge_why, saved_why, sizeof(saved_why));
}

/* The type of an expression the interpreter evaluates where a number or a
 * string can go: a string when it has a string constant, a name with a $,
 * or a FUNCTION that returns a string. */
static uint8_t source_expr_type_guess(BCCompiler * cs, const char * expr) {
    if (source_text_has_string_signal(expr)) return T_STR;
    for (const char * q = expr; *q;) {
        if (!isnamestart((unsigned char)*q) || (q > expr && isnamechar((unsigned char)q[-1]))) {
            q++;
            continue;
        }
        const char * w = q;
        while (isnamechar((unsigned char)*q)) q++;
        int sf = bc_find_subfun(cs, w, (int)(q - w));
        if (sf >= 0 && cs->subfuns[sf].return_type == T_STR) return T_STR;
    }
    return T_NBR;
}

/* Compile the expression at *pp, whose text ends at end (NULL: at the end
 * of the string). One the compiler cannot compile (a call it cannot make, a
 * string where want is a number) is evaluated by the interpreter, which
 * raises the error, if there is one, when the expression is evaluated; the
 * statement holding it stays compiled. want is the type the statement needs:
 * T_NBR or T_INT, or 0 for either a number or a string. Returns the type
 * compiled. */
static uint8_t source_parse_expression_bridged(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp,
                                               const char * end, uint8_t want) {
    const char * start = *pp;
    if (cs->has_error) return source_parse_expression(fe, cs, pp);
    SourceCheckpoint ck;
    source_checkpoint(cs, &ck);
    uint8_t type = source_parse_expression(fe, cs, pp);
    if (cs->error_hard || (!cs->has_error && (type != T_STR || !want))) return type;

    char error_msg[sizeof(cs->error_msg)];
    const int had_error = cs->has_error, error_line = cs->error_line;
    memcpy(error_msg, cs->error_msg, sizeof(error_msg));
    source_rollback(cs, &ck);
    if (had_error)
        source_bridge_because(error_msg, strlen(error_msg));
    else
        source_bridge_because("a string where a number goes", 28);
    if (!end) end = start + strlen(start);
    size_t len = (size_t)(end - start);
    while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\t')) len--;
    char expr[STRINGSIZE];
    if (len >= sizeof(expr)) len = sizeof(expr) - 1;
    memcpy(expr, start, len);
    expr[len] = 0;
    uint8_t bridged = want ? want : source_expr_type_guess(cs, expr);
    char msg[MAXERRMSG];
    if (len && source_try_bridge_expr(cs, expr, bridged, msg, sizeof(msg))) {
        *pp = end;
        return bridged;
    }
    source_rollback(cs, &ck);
    if (had_error) {
        cs->has_error = 1;
        cs->error_line = error_line;
        memcpy(cs->error_msg, error_msg, sizeof(error_msg));
        return type;
    }
    return source_parse_expression(fe, cs, pp); /* the string, for the caller's error */
}

/* A condition, to the end of the text: see source_parse_expression_bridged */
static uint8_t source_parse_condition(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    SourceShadowMark shadow;
    source_shadow_mark(cs, *pp, &shadow);
    uint8_t type = source_parse_expression_bridged(fe, cs, pp, NULL, T_NBR);
    if (type == T_INT || type == T_NBR) source_shadow_check(fe, cs, &shadow, *pp, (uint16_t)(type | BC_SHADOW_COND));
    return type;
}

static void source_compile_statement_list(BCSourceFrontend * fe, BCCompiler * cs, const char * text,
                                          int count_first) {
    const char * p = text;
    int first = 1;
    while (*p && !cs->has_error) {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') break;
        if (first) {
            if (count_first && cs->stmt_markers && *p != ':') bc_emit_byte(cs, OP_STMT_COUNT);
        } else if (*p != ':') {
            source_emit_stmt_marker(cs);
        }
        first = 0;

        const char * start = p;
        const char * kw_probe = p;
        int if_statement = source_keyword(&kw_probe, "IF");
        int in_string = 0;
        while (*p) {
            if (*p == '"') in_string = !in_string;
            if (!in_string && ((!if_statement && *p == ':') || *p == '\'')) break;
            p++;
        }

        char stmt[STRINGSIZE + 1];
        size_t len = (size_t)(p - start);
        if (len > STRINGSIZE) len = STRINGSIZE;
        memcpy(stmt, start, len);
        stmt[len] = '\0';
        source_compile_stmt(fe, cs, stmt);

        if (*p == ':') {
            p++;
            continue;
        }
        break;
    }
}

/* Compile a single-line IF then/else clause. A clause consisting of a bare
 * line number is an implicit GOTO to that line (e.g. `IF c THEN 100`), matching
 * the interpreter's cmd_if behaviour. */
static void source_compile_if_clause(BCSourceFrontend * fe, BCCompiler * cs, const char * clause,
                                     int count_first) {
    const char * c = clause;
    source_skip_space(&c);
    if (isdigit((unsigned char)*c)) {
        char buf[STRINGSIZE + 1];
        snprintf(buf, sizeof(buf), "GOTO %s", c);
        source_compile_statement_list(fe, cs, buf, count_first);
        return;
    }
    source_compile_statement_list(fe, cs, clause, count_first);
}

static void source_compile_if(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    /* `IF cond GOTO target` is shorthand for `IF cond THEN GOTO target`. When
     * THEN is absent the GOTO keyword separates condition from the then-clause
     * and is retained as the body of that clause. */
    const char * then_kw = source_find_keyword_outside_string(p, "THEN");
    const char * cond_end;
    const char * then_start;
    if (then_kw) {
        cond_end = then_kw;
        then_start = then_kw + 4;
    } else {
        const char * goto_kw = source_find_keyword_outside_string(p, "GOTO");
        if (!goto_kw) {
            bc_set_error(cs, "IF without THEN");
            *pp = p;
            return;
        }
        cond_end = goto_kw;
        then_start = goto_kw;
    }

    char cond[STRINGSIZE + 1];
    size_t cond_len = (size_t)(cond_end - p);
    if (cond_len > STRINGSIZE) cond_len = STRINGSIZE;
    memcpy(cond, p, cond_len);
    cond[cond_len] = '\0';
    const char * cond_p = cond;
    int saved_ctrlval_numeric_hint = source_ctrlval_numeric_hint;
    source_ctrlval_numeric_hint = source_stmt_contains_ctrlval_call(cond) &&
                                  !source_text_has_string_signal(cond);
    uint8_t cond_type = source_parse_condition(fe, cs, &cond_p);
    source_ctrlval_numeric_hint = saved_ctrlval_numeric_hint;
    if (cs->has_error) {
        *pp = p;
        return;
    }
    if (cond_type == T_STR) {
        bc_set_error(cs, "IF requires a numeric condition");
        *pp = p;
        return;
    }
    source_statement_end(cs, cond_p);
    if (cs->has_error) {
        *pp = p;
        return;
    }

    uint32_t false_patch = source_emit_jmp_placeholder(cs, OP_JZ);

    if (source_line_empty_or_comment(then_start)) {
        bc_nest_push(cs, NEST_IF);
        BCNestEntry * ne = bc_nest_top(cs);
        if (ne) {
            ne->addr1 = false_patch;
            ne->addr2 = 0xFFFFFFFF;
        }
        *pp = then_start + strlen(then_start);
        return;
    }

    const char * else_kw = source_find_keyword_outside_string(then_start, "ELSE");
    char then_stmt[STRINGSIZE + 1];
    size_t then_len = else_kw ? (size_t)(else_kw - then_start) : strlen(then_start);
    if (then_len > STRINGSIZE) then_len = STRINGSIZE;
    memcpy(then_stmt, then_start, then_len);
    then_stmt[then_len] = '\0';
    source_compile_if_clause(fe, cs, then_stmt, else_kw == NULL);
    if (cs->has_error) {
        *pp = then_start;
        return;
    }

    if (else_kw) {
        uint32_t end_patch = source_emit_jmp_placeholder(cs, OP_JMP);
        source_patch_jmp_here(cs, false_patch);
        source_compile_if_clause(fe, cs, else_kw + 4, 1);
        source_patch_jmp_here(cs, end_patch);
        *pp = else_kw + strlen(else_kw);
        return;
    }

    source_patch_jmp_here(cs, false_patch);
    *pp = then_start + strlen(then_start);
}

static void source_compile_elseif(BCSourceFrontend * fe, BCCompiler * cs, const char ** pp) {
    BCNestEntry * ne = bc_nest_top(cs);
    if (!ne || ne->type != NEST_IF) {
        bc_set_error(cs, "ELSEIF without matching IF");
        return;
    }

    uint32_t end_patch = source_emit_jmp_placeholder(cs, OP_JMP);
    if (ne->exit_fixup_count < 64) ne->exit_fixups[ne->exit_fixup_count++] = end_patch;
    if (ne->addr1 != 0xFFFFFFFF) source_patch_jmp_here(cs, ne->addr1);

    const char * p = *pp;
    const char * then_kw = source_find_keyword_outside_string(p, "THEN");
    if (!then_kw) {
        bc_set_error(cs, "ELSEIF without THEN");
        *pp = p;
        return;
    }

    char cond[STRINGSIZE + 1];
    size_t cond_len = (size_t)(then_kw - p);
    if (cond_len > STRINGSIZE) cond_len = STRINGSIZE;
    memcpy(cond, p, cond_len);
    cond[cond_len] = '\0';
    const char * cond_p = cond;
    int saved_ctrlval_numeric_hint = source_ctrlval_numeric_hint;
    source_ctrlval_numeric_hint = source_stmt_contains_ctrlval_call(cond) &&
                                  !source_text_has_string_signal(cond);
    uint8_t cond_type = source_parse_condition(fe, cs, &cond_p);
    source_ctrlval_numeric_hint = saved_ctrlval_numeric_hint;
    if (cond_type == T_STR) bc_set_error(cs, "ELSEIF requires a numeric condition");
    source_statement_end(cs, cond_p);
    if (cs->has_error) {
        *pp = p;
        return;
    }

    ne->addr1 = source_emit_jmp_placeholder(cs, OP_JZ);
    const char * then_start = then_kw + 4;
    if (source_line_empty_or_comment(then_start)) {
        *pp = then_start + strlen(then_start);
        return;
    }

    source_compile_stmt(fe, cs, then_start);
    *pp = then_start + strlen(then_start);
}

static void source_compile_else(BCCompiler * cs, const char ** pp) {
    BCNestEntry * ne = bc_nest_top(cs);
    if (!ne || ne->type != NEST_IF) {
        bc_set_error(cs, "ELSE without matching IF");
        return;
    }
    uint32_t end_patch = source_emit_jmp_placeholder(cs, OP_JMP);
    if (ne->exit_fixup_count < 64) ne->exit_fixups[ne->exit_fixup_count++] = end_patch;
    if (ne->addr1 != 0xFFFFFFFF) source_patch_jmp_here(cs, ne->addr1);
    ne->addr1 = 0xFFFFFFFF;
    ne->has_else = 1;
    const char * p = *pp;
    source_skip_space(&p);
    *pp = p;
}

static void source_compile_endif(BCCompiler * cs) {
    BCNestEntry * ne = bc_nest_top(cs);
    if (!ne || ne->type != NEST_IF) {
        /* MMBasic interpreter quirk: a stray ENDIF (no matching IF) is
         * silently ignored.  Real programs depend on this — e.g.
         * Picovaders.bas has one at the end of Draw_Bomb. */
        return;
    }
    if (ne->addr1 != 0xFFFFFFFF) source_patch_jmp_here(cs, ne->addr1);
    for (int i = 0; i < ne->exit_fixup_count; i++)
        source_patch_jmp_here(cs, ne->exit_fixups[i]);
    bc_nest_pop(cs);
}

// Phase 7: does the statement text reference any user-defined SUB or
// FUNCTION we have flagged as `.bridged`?  If so, native statement
// compilation can't express it — any arg evaluation would try to load a
// struct slot — so we bridge the whole line.  Scans identifier-shaped
// tokens and checks against cs->subfuns[].
static int source_stmt_references_bridged_subfun(BCCompiler * cs, const char * stmt) {
    const char * p = stmt;
    int in_str = 0;
    while (*p) {
        if (*p == '\"') {
            in_str = !in_str;
            p++;
            continue;
        }
        if (in_str) {
            p++;
            continue;
        }
        if (!isnamestart((unsigned char)*p)) {
            p++;
            continue;
        }
        const char * nstart = p;
        while (isnamechar((unsigned char)*p) && *p != '.') p++;
        if (*p == '$' || *p == '%' || *p == '!') p++;
        int nlen = (int)(p - nstart);
        if (nlen == 0) continue;
        /* Ignore trailing suffix for sub-name match — BCSubFun stores names
         * without type suffix. */
        int match_len = nlen;
        unsigned char last = (unsigned char)nstart[nlen - 1];
        if (last == '$' || last == '%' || last == '!') match_len--;
        int sf_idx = bc_find_subfun(cs, nstart, match_len);
        if (sf_idx >= 0 && cs->subfuns[sf_idx].bridged) return 1;
    }
    return 0;
}

/* Detect a `name:` label definition at *pp, register it pointing at
 * cs->code_len, advance *pp past the colon, and return 1. Otherwise
 * leave *pp untouched and return 0.  Follows the interpreter's
 * tokeniser: a label is the first thing on a line and the colon
 * follows the name directly, so `T : T` is two calls to SUB T.
 * Reserved-keyword check skips obvious statements that can't be
 * labels. */
static int source_try_register_label(BCCompiler * cs, const char ** pp) {
    const char * p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (!(*p) || (!isalpha((unsigned char)*p) && *p != '_')) return 0;
    const char * q = p;
    while (isalnum((unsigned char)*q) || *q == '_' || *q == '.') q++;
    int name_len = (int)(q - p);
    const char * cs_q = q;
    if (*cs_q != ':' || cs_q[1] == '=') return 0;
    if (name_len <= 0 || name_len > BC_MAX_LABEL_NAME) return 0;

    static const char * reserved[] = {
        "IF", "FOR", "DO", "WHILE", "SUB", "FUNCTION",
        "SELECT", "END", "EXIT", "NEXT", "LOOP", "RETURN",
        "GOTO", "GOSUB", "DIM", "LOCAL", "STATIC", "CONST",
        "PRINT", "INPUT", "OPEN", "CLOSE", "DATA", "READ",
        "RESTORE", "REM", "OPTION", "ON", "ELSE", "ELSEIF",
        "THEN", "TO", "STEP", "AS", "CASE", "DEFAULT",
        NULL};
    for (int i = 0; reserved[i]; i++) {
        size_t rl = strlen(reserved[i]);
        if ((size_t)name_len == rl && strncasecmp(p, reserved[i], rl) == 0)
            return 0;
    }

    char buf[BC_MAX_LABEL_NAME + 1];
    memcpy(buf, p, name_len);
    buf[name_len] = '\0';

    /* Resolve forward refs (label was used by GOTO before it was
     * defined): patch the placeholder entry in-place instead of
     * adding a duplicate. */
    int hit = -1;
    for (uint16_t i = 0; i < cs->labelmap_count; i++) {
        if (strcasecmp(cs->labelmap[i].name, buf) == 0) {
            hit = (int)i;
            break;
        }
    }
    if (hit >= 0) {
        if (cs->labelmap[hit].offset != 0xFFFFFFFF) {
            bc_set_error(cs, "Duplicate label '%s'", buf);
            return 0;
        }
        cs->labelmap[hit].offset = cs->code_len;
        cs->labelmap[hit].data_index = cs->data_count;
    } else {
        bc_add_labelmap_entry(cs, buf, cs->code_len);
    }
    if (cs->current_subfun >= 0 && cs->code_len < cs->sub_first_label) cs->sub_first_label = cs->code_len; // a GOTO target
    *pp = cs_q + 1;
    return 1;
}

static void source_compile_statement(BCSourceFrontend * fe, BCCompiler * cs, const char * stmt) {
    const char * p = stmt;
    source_skip_space(&p);
    {
        const char * q = p;
        if (source_keyword(&q, "ERASE"))
            source_note_erase(cs, q);
        else if (source_keyword(&q, "CLEAR")) {
            // Preserve declarations still pending from the forward pass.
            for (uint16_t i = 0; i < cs->slot_count; i++)
                if (cs->slots[i].dimmed == 1 && !cs->slots[i].is_const) cs->slots[i].dimmed = 0;
        }
    }

    /* Phase 7 early-bridge: if the statement touches a user sub/fun with a
     * struct parameter or struct return, bridge the whole line.  Native
     * arg evaluation can't load struct slots.  Skip for SUB / FUNCTION /
     * END declarations — the name there is the definition, not a call. */
    {
        const char * probe = stmt;
        source_skip_space(&probe);
        int is_def = (strncasecmp(probe, "SUB", 3) == 0 && !isnamechar((unsigned char)probe[3])) ||
                     (strncasecmp(probe, "FUNCTION", 8) == 0 && !isnamechar((unsigned char)probe[8])) ||
                     (strncasecmp(probe, "END", 3) == 0 && !isnamechar((unsigned char)probe[3])) ||
                     (strncasecmp(probe, "EXIT", 4) == 0 && !isnamechar((unsigned char)probe[4])) ||
                     (strncasecmp(probe, "LOCAL", 5) == 0 && !isnamechar((unsigned char)probe[5])) ||
                     (strncasecmp(probe, "STATIC", 6) == 0 && !isnamechar((unsigned char)probe[6]));
        const int is_control = source_stmt_is_control(stmt);
        if (!is_def && !is_control && source_stmt_references_bridged_subfun(cs, stmt)) {
            const char * line_end = stmt;
            while (*line_end && *line_end != ':' && *line_end != '\'') line_end++;
            size_t len = (size_t)(line_end - stmt);
            if (len >= STRINGSIZE) len = STRINGSIZE - 1;
            char tmp[STRINGSIZE];
            memcpy(tmp, stmt, len);
            tmp[len] = 0;
            source_emit_bridge_for_stmt(cs, tmp);
            return;
        }

        /* CTRLVAL() is dynamically typed: numeric for most controls, string
         * for captions/text/display boxes. The source compiler cannot infer
         * that from syntax, so route statements that touch it through the
         * interpreter instead of guessing the bridge return opcode. */
        if (!is_def && !is_control && source_stmt_contains_ctrlval_call(stmt)) {
            size_t len = source_stmt_len_before_comment(stmt);
            if (len >= STRINGSIZE) len = STRINGSIZE - 1;
            char tmp[STRINGSIZE];
            memcpy(tmp, stmt, len);
            tmp[len] = 0;
            source_emit_bridge_for_stmt(cs, tmp);
            return;
        }

        /* File numbers: source_parse_file_number() and the native
         * PRINT # / LINE INPUT # syscalls bake the file number into a
         * compile-time aux byte. The interpreter accepts `#fnbr` where
         * fnbr is a runtime variable, and #0 (the console), and raises
         * "File number" at run time for one out of range, so a file
         * statement with `#<non-digit>` or a literal outside
         * 1..MAXOPENFILES is bridged whole. Scan the statement for an
         * unquoted '#' and peek the next non-space char, skipping
         * string literals to avoid matching '#' inside text. A control
         * statement is compiled, and the statements in it bridged one by one. */
        if (!is_control) {
            int has_var_fnbr = 0;
            const char * scan = stmt;
            int in_str = 0;
            while (*scan && *scan != '\n' && *scan != '\'') {
                char c = *scan;
                if (c == '"') {
                    in_str = !in_str;
                    scan++;
                    continue;
                }
                if (!in_str && c == '#') {
                    const char * q = scan + 1;
                    while (*q == ' ' || *q == '\t') q++;
                    if (*q && !isdigit((unsigned char)*q)) {
                        has_var_fnbr = 1;
                        break;
                    }
                    if (*q) {
                        long n = strtol(q, NULL, 10);
                        if (n < 1 || n > MAXOPENFILES) {
                            has_var_fnbr = 1;
                            break;
                        }
                    }
                }
                scan++;
            }
            if (has_var_fnbr) {
                const char * line_end = stmt;
                int s_in_str = 0;
                while (*line_end && *line_end != '\n') {
                    if (*line_end == '"') s_in_str = !s_in_str;
                    if (!s_in_str && (*line_end == ':' || *line_end == '\'')) break;
                    line_end++;
                }
                size_t len = (size_t)(line_end - stmt);
                if (len >= STRINGSIZE) len = STRINGSIZE - 1;
                char tmp[STRINGSIZE];
                memcpy(tmp, stmt, len);
                tmp[len] = 0;
                source_emit_bridge_for_stmt(cs, tmp);
                return;
            }
        }
    }

    if (*p == '?') {
        p++;
        source_compile_print(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "PRINT")) {
        source_compile_print(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "OPTION")) {
        /* The compiler applies OPTION ESCAPE to the string constants it
         * compiles; every OPTION also runs in the interpreter so the
         * runtime settings (BASE, ANGLE, EXPLICIT, …) and OPTION LIST
         * behave as under RUN. */
        const char * op = p;
        source_skip_space(&op);
        if (source_keyword(&op, "ESCAPE")) fe->escape_active = 1;
        if (source_keyword(&op, "DEFAULT")) {
            int t = source_option_default_word(op);
            if (t >= 0 && cs->current_subfun < 0) cs->default_type = (uint8_t)t;
        }
        size_t len = source_stmt_len_before_comment(stmt);
        if (len >= STRINGSIZE) len = STRINGSIZE - 1;
        char tmp[STRINGSIZE];
        memcpy(tmp, stmt, len);
        tmp[len] = 0;
        source_emit_bridge_for_stmt(cs, tmp);
        return;
    }

    if (source_keyword(&p, "TYPE")) {
        // TYPE <name> … END TYPE — record the shape into g_structtbl so DIM
        // with `AS <name>` can resolve struct_idx at compile time.  --interp
        // also runs PrepareProgramExt, but InitBasic zeros g_structtbl and
        // PrepareProgram frees stale entries on every program load, so the
        // double-population is either identical or a clean no-op.  In --vm
        // mode this is the only writer.  Block alignment padding is applied
        // on END TYPE via GetStructAlignment inside PrepareProgramExt — we
        // mirror that when finalizing below.
        source_skip_space(&p);
        unsigned char tname[MAXVARLEN + 1];
        int tlen = 0;
        while (isnamechar((unsigned char)*p) && tlen < MAXVARLEN) {
            tname[tlen++] = (unsigned char)mytoupper(*p);
            p++;
        }
        tname[tlen] = 0;
        if (tlen == 0) {
            bc_set_error(cs, "Invalid TYPE name");
            return;
        }
        if (FindStructType(tname) >= 0) {
            // Already registered (e.g. by PrepareProgramExt in compare mode).
            // Skip members silently; the existing shape still matches.
            fe->in_type_block = 1;
            fe->struct_def_inprogress = NULL;
            return;
        }
        if (g_structcnt >= MAX_STRUCT_TYPES) {
            bc_set_limit_error(cs, "Too many structure types");
            return;
        }
        struct s_structdef * sd = (struct s_structdef *)GetMemory(sizeof(struct s_structdef));
        memset(sd, 0, sizeof(*sd));
        memcpy(sd->name, tname, tlen + 1);
        fe->struct_def_inprogress = sd;
        fe->in_type_block = 1;
        return;
    }

    if (source_keyword(&p, "CONST")) {
        source_compile_const(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "DIM")) {
        source_compile_dim(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "DATA")) {
        source_compile_data(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "READ")) {
        source_compile_read(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "RESTORE")) {
        source_skip_space(&p);
        /* Bare RESTORE: rewind data pointer to 0. */
        if (*p == '\0' || *p == '\'' || *p == ':') {
            bc_emit_byte(cs, OP_RESTORE);
            source_statement_end(cs, p);
            return;
        }
        /* As the interpreter: a string names a label, a number (or a
         * numeric variable) is a line, and any other name is a label. A
         * line or a string is looked up when the statement runs. */
        int run_how = -1;
        if (*p == '"' || *p == '+' || *p == '-' || *p == '.' || isdigit((unsigned char)*p)) {
            run_how = (*p == '"') ? BC_TARGET_RESTORE_LABEL : BC_TARGET_RESTORE;
        } else if (isalpha((unsigned char)*p) || *p == '_') {
            int n = 0;
            while (isnamechar((unsigned char)p[n])) n++;
            if (p[n] == '$' || p[n] == '%' || p[n] == '!') n++;
            uint16_t vslot;
            int vlocal, varray;
            uint8_t vtype;
            if (source_lookup_known_var(cs, p, n, &vslot, &vlocal, &vtype, &varray) ||
                bc_find_slot(cs, p, n) != 0xFFFF)
                run_how = BC_TARGET_RESTORE; /* (its type decides, below) */
        }
        if (run_how >= 0) {
            const char * e = p;
            uint8_t type = source_parse_expression(fe, cs, &e);
            if (cs->has_error) return;
            if (type == T_STR)
                run_how = BC_TARGET_RESTORE_LABEL;
            else if (run_how == BC_TARGET_RESTORE_LABEL) {
                bc_set_error(cs, "Expected a string");
                return;
            } else
                source_emit_int_conversion(cs, type);
            bc_emit_byte(cs, OP_TARGET);
            bc_emit_byte(cs, (uint8_t)run_how);
            cs->run_targets = 1;
            source_statement_end(cs, e);
            return;
        }
        /* RESTORE <label>: seek data pointer to the data_index recorded
         * when <label> was defined.  Forward refs go through the
         * is_data_index fixup. */
        if (isalpha((unsigned char)*p) || *p == '_') {
            char name[BC_MAX_LABEL_NAME + 1];
            int n = 0;
            while ((isalnum((unsigned char)*p) || *p == '_' || *p == '.') &&
                   n < BC_MAX_LABEL_NAME) {
                name[n++] = *p++;
            }
            name[n] = '\0';
            if (source_label_too_long(cs, p)) return;
            bc_emit_byte(cs, OP_RESTORE_DATA);
            uint32_t patch = cs->code_len;
            bc_emit_u16(cs, 0);
            int idx = -1;
            for (uint16_t i = 0; i < cs->labelmap_count; i++) {
                if (strcasecmp(cs->labelmap[i].name, name) == 0) {
                    idx = (int)i;
                    break;
                }
            }
            if (idx >= 0 && cs->labelmap[idx].data_index != 0xFFFF) {
                bc_patch_u16(cs, patch, cs->labelmap[idx].data_index);
            } else {
                bc_add_fixup_label_data_index(cs, patch, name);
            }
            source_statement_end(cs, p);
            return;
        }
        bc_set_error(cs, "Expected label name after RESTORE");
        return;
    }

    if (source_keyword(&p, "INC")) {
        source_compile_inc(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "FASTGFX")) {
        source_compile_fastgfx(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "FRAMEBUFFER")) {
        source_compile_framebuffer(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    /* SAVE forms (SAVE IMAGE, SAVE COMPRESSED IMAGE, SAVE DATA, bare SAVE)
     * drop through to the OP_BRIDGE_CMD fallback at the bottom of this
     * function. The interpreter's cmd_save handles every variant and
     * FileIO.c now routes its raw f_write calls through POSIX on host,
     * so SAVE IMAGE under FRUN writes real BMP files just like RUN. */

    if (source_keyword(&p, "RANDOMIZE")) {
        uint8_t type = source_parse_expression(fe, cs, &p);
        source_emit_int_conversion(cs, type);
        bc_emit_byte(cs, OP_RANDOMIZE);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "PAUSE")) {
        uint8_t type = source_parse_expression(fe, cs, &p);
        source_emit_int_conversion(cs, type);
        bc_emit_byte(cs, OP_PAUSE);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "SETPIN")) {
        source_compile_setpin(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "PWM")) {
        source_compile_pwm(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "SERVO")) {
        source_compile_servo(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "ERROR")) {
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') {
            bc_emit_byte(cs, OP_ERROR_EMPTY);
        } else {
            uint8_t type = source_parse_expression(fe, cs, &p);
            if (type != T_STR) bc_set_error(cs, "ERROR requires a string argument");
            bc_emit_byte(cs, OP_ERROR_S);
        }
        source_statement_end(cs, p);
        return;
    }

    /* OPEN, CLOSE, DRIVE, SEEK, MKDIR, CHDIR, RMDIR, KILL, RENAME, COPY
     * and FILES fall through to the OP_BRIDGE_CMD fallback: the
     * interpreter's commands resolve paths, report errors and keep the
     * table of open files that the VM's PRINT # and LINE INPUT # use.
     * So do RUN and CHAIN, which leave the VM before they load a program. */

    if (source_keyword(&p, "CLS")) {
        source_compile_cls(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "COLOUR") || source_keyword(&p, "COLOR")) {
        uint8_t type;
        int argc = 0;
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') {
            bc_set_error(cs, "Argument count");
            return;
        }
        type = source_parse_expression(fe, cs, &p);
        if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR)) {
            bc_set_error(cs, "COLOUR requires numeric arguments");
            return;
        }
        argc = 1;
        source_skip_space(&p);
        if (*p == ',') {
            p++;
            type = source_parse_expression(fe, cs, &p);
            if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR)) {
                bc_set_error(cs, "COLOUR requires numeric arguments");
                return;
            }
            argc = 2;
        }
        source_emit_syscall_noaux(cs, BC_SYS_GFX_COLOUR, (uint8_t)argc);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "FONT")) {
        uint8_t type;
        int argc = 0;
        source_skip_space(&p);
        if (*p == '#') p++;
        if (*p == '\0' || *p == '\'') {
            bc_set_error(cs, "Argument count");
            return;
        }
        type = source_parse_expression(fe, cs, &p);
        if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR)) {
            bc_set_error(cs, "FONT requires numeric arguments");
            return;
        }
        argc = 1;
        source_skip_space(&p);
        if (*p == ',') {
            p++;
            type = source_parse_expression(fe, cs, &p);
            if (((type & (T_INT | T_NBR)) == 0) || (type & T_STR)) {
                bc_set_error(cs, "FONT requires numeric arguments");
                return;
            }
            argc = 2;
        }
        source_emit_syscall_noaux(cs, BC_SYS_GFX_FONT, (uint8_t)argc);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "BOX")) {
        source_compile_gfx_args(fe, cs, &p, "BOX", BC_SYS_GFX_BOX,
                                4, BC_BOX_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "RBOX")) {
        source_compile_gfx_args(fe, cs, &p, "RBOX", BC_SYS_GFX_RBOX,
                                4, BC_BOX_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "ARC")) {
        source_compile_gfx_args(fe, cs, &p, "ARC", BC_SYS_GFX_ARC,
                                6, BC_BOX_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "TRIANGLE")) {
        source_compile_gfx_args(fe, cs, &p, "TRIANGLE", BC_SYS_GFX_TRIANGLE,
                                6, BC_TRIANGLE_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "POLYGON")) {
        source_compile_polygon(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "CIRCLE")) {
        source_compile_gfx_args(fe, cs, &p, "CIRCLE", BC_SYS_GFX_CIRCLE,
                                3, BC_BOX_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    {
        const char * q = p;
        if (source_keyword(&q, "LINE")) {
            const char * r = q;
            source_skip_space(&r);
            if (source_keyword(&r, "INPUT")) {
                p = r;
                source_compile_line_input(fe, cs, &p);
                source_statement_end(cs, p);
                return;
            }
        }
    }

    if (source_keyword(&p, "LINE")) {
        source_compile_gfx_args(fe, cs, &p, "LINE", BC_SYS_GFX_LINE,
                                2, BC_LINE_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "PIXEL")) {
        source_compile_gfx_args(fe, cs, &p, "PIXEL", BC_SYS_GFX_PIXEL,
                                2, BC_PIXEL_ARG_COUNT, 0);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "TEXT")) {
        source_compile_gfx_args(fe, cs, &p, "TEXT", BC_SYS_GFX_TEXT,
                                3, BC_TEXT_ARG_COUNT, 1);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "SELECT")) {
        source_compile_select_case(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "CASE")) {
        source_compile_case(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "LOCAL")) {
        source_compile_local(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "STATIC")) {
        source_compile_static(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "SUB")) {
        source_compile_sub(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "FUNCTION")) {
        source_compile_function(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "ELSEIF")) {
        source_compile_elseif(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "ELSE")) {
        const char * q = p;
        source_skip_space(&q);
        if (source_keyword(&q, "IF")) {
            source_compile_elseif(fe, cs, &q);
            source_statement_end(cs, q);
            return;
        }
        source_compile_else(cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "ENDIF") || source_keyword(&p, "END IF")) {
        source_compile_endif(cs);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "END")) {
        source_skip_space(&p);
        if (source_keyword(&p, "SUB")) {
            source_compile_end_sub(cs);
            source_statement_end(cs, p);
            return;
        }
        if (source_keyword(&p, "FUNCTION")) {
            source_compile_end_function(cs);
            source_statement_end(cs, p);
            return;
        }
        if (source_keyword(&p, "SELECT")) {
            source_compile_end_select(cs);
            source_statement_end(cs, p);
            return;
        }
        source_emit_end(cs);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "DO")) {
        source_compile_do(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "LOOP")) {
        source_compile_loop(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "EXIT")) {
        source_compile_exit(cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "IRETURN")) {
        /* Ends a label or numbered line interrupt handler, or in a SUB the
         * interrupt's SUB. The labels and numbered lines are kept for the VM
         * to find a handler by. */
        if (bc_nest_find(cs, NEST_FUNCTION)) {
            bc_set_error(cs, "IRETURN in a FUNCTION");
            return;
        }
        int in_sub = bc_nest_find(cs, NEST_SUB) != NULL;
        bc_emit_byte(cs, OP_IRETURN);
        bc_emit_byte(cs, (uint8_t)in_sub);
        if (in_sub) {
            bc_emit_byte(cs, OP_LEAVE_FRAME);
            bc_emit_byte(cs, OP_RET_SUB);
        }
        cs->run_targets = 1;
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "CONTINUE")) {
        source_compile_continue(cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "IF")) {
        source_compile_if(fe, cs, &p);
        return;
    }

    if (source_keyword(&p, "FOR")) {
        source_compile_for(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "NEXT")) {
        source_compile_next(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "GOTO")) {
        source_compile_goto(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "GOSUB")) {
        source_compile_gosub(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    {
        /* `ON expr GOTO|GOSUB ...` computed branch. Other ON forms (ON ERROR,
         * ON KEY, ...) have no GOTO/GOSUB keyword and fall through to bridge. */
        const char * on_start = p;
        if (source_keyword(&p, "ON")) {
            if (source_find_keyword_outside_string(p, "GOTO") ||
                source_find_keyword_outside_string(p, "GOSUB")) {
                source_compile_on(fe, cs, &p);
                source_statement_end(cs, p);
                return;
            }
            p = on_start;
        }
    }

    if (source_keyword(&p, "RETURN")) {
        bc_emit_byte(cs, OP_RETURN);
        source_statement_end(cs, p);
        return;
    }

    if (source_keyword(&p, "LET")) {
        source_compile_assignment(fe, cs, &p);
        source_statement_end(cs, p);
        return;
    }

    if (isnamestart((unsigned char)*p)) {
        const char * probe = p;
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t type = 0;
        /* A statement that begins with a built-in command keyword is that
         * command, even if a same-named variable or sub exists — let it bridge
         * to the interpreter rather than be parsed as an assignment/call. The
         * bare name (suffix excluded) is what the command table holds; an
         * assignment command such as MID$( is held with its suffix and '('. */
        int is_var = source_parse_varname(&probe, name, &name_len, &type) &&
                     !source_name_is_command(name, type ? name_len - 1 : name_len);
        if (is_var) {
            const char * q = probe;
            source_skip_space(&q);
            if (*q == '(' && source_name_is_bracket_command(name, name_len)) is_var = 0;
        }
        if (is_var) {
            source_skip_space(&probe);
            if (*probe == '=') {
                source_compile_assignment(fe, cs, &p);
                source_statement_end(cs, p);
                return;
            }
            const char * after_name = probe;
            if (*probe == '(') {
                int depth = 0;
                do {
                    if (*probe == '(')
                        depth++;
                    else if (*probe == ')')
                        depth--;
                    else if (*probe == '\0')
                        break;
                    probe++;
                } while (depth > 0);
                source_skip_space(&probe);
                if (*probe == '=') {
                    source_compile_assignment(fe, cs, &p);
                    source_statement_end(cs, p);
                    return;
                }
            }

            int sf_idx = bc_find_subfun(cs, name, name_len);
            if (sf_idx >= 0 && cs->subfuns[sf_idx].return_type == 0 &&
                !cs->subfuns[sf_idx].bridged) {
                p = after_name;
                int nargs = source_compile_call_args(fe, cs, &p, 0, sf_idx);
                if (!cs->has_error) {
                    bc_emit_byte(cs, OP_CALL_SUB);
                    bc_emit_u16(cs, (uint16_t)sf_idx);
                    bc_emit_byte(cs, (uint8_t)nargs);
                }
                source_statement_end(cs, p);
                return;
            }
            /* Fall through to OP_BRIDGE_CMD at the bottom — either no such
             * user-defined sub, or the sub takes a struct param and the
             * interpreter owns it (Phase 7). */
        }
    }

    /* Any other command: the interpreter runs it. */
    {
        char msg[MAXERRMSG];
        if (!source_try_bridge_stmt(cs, stmt, msg, sizeof(msg)))
            bc_set_error(cs, "Unsupported source command near: %.24s", p);
    }
}

static void source_compile_line(BCSourceFrontend * fe, BCCompiler * cs, const char * line) {
    bc_crash_checkpoint(BC_CK_LINE_ENTER, "line: enter");
    bc_crash_snapshot_cs(cs);
    const char * p = line;
    source_skip_space(&p);

    /* Inside a FUNCTION foo() AS <struct> body — skip every line until we
     * see `END FUNCTION`.  The interpreter owns such functions (calls reach
     * them via bridged cmd_let); the VM doesn't emit any bytecode for the
     * body. */
    if (fe->in_struct_fn) {
        const char * cp = p;
        if (isdigit((unsigned char)*cp)) {
            char * end = NULL;
            (void)strtol(cp, &end, 10);
            if (end != cp) {
                cp = end;
                source_skip_space(&cp);
            }
        }
        if ((strncasecmp(cp, "END FUNCTION", 12) == 0 && !isnamechar((unsigned char)cp[12])) ||
            (strncasecmp(cp, "END SUB", 7) == 0 && !isnamechar((unsigned char)cp[7]))) {
            fe->in_struct_fn = 0;
        }
        return;
    }

    /* Inside a TYPE block — consume member lines silently until END TYPE.
     * We also register members into `fe->struct_def_inprogress` so --vm mode
     * (which skips PrepareProgramExt) still ends up with a populated
     * g_structtbl.  Skip any leading line-number prefix so tests that use
     * numbered lines still terminate on `999 END TYPE`. */
    if (fe->in_type_block) {
        const char * cp = p;
        if (isdigit((unsigned char)*cp)) {
            char * end = NULL;
            (void)strtol(cp, &end, 10);
            if (end != cp) {
                cp = end;
                source_skip_space(&cp);
            }
        }
        if (strncasecmp(cp, "END TYPE", 8) == 0 && !isnamechar((unsigned char)cp[8])) {
            struct s_structdef * sd = fe->struct_def_inprogress;
            if (sd) {
                if (sd->num_members > 0 && g_structcnt < MAX_STRUCT_TYPES) {
                    // Pad total_size to natural alignment so arrays of structs
                    // stay aligned (upstream PrepareProgramExt does the same).
                    int align = GetStructAlignment(sd);
                    if (align > 1 && (sd->total_size % align) != 0)
                        sd->total_size = ((sd->total_size + align - 1) / align) * align;
                    g_structtbl[g_structcnt++] = sd;
                } else {
                    int empty = (sd->num_members == 0);
                    FreeMemory((unsigned char *)sd);
                    if (empty) bc_set_error(cs, "TYPE has no members");
                }
                fe->struct_def_inprogress = NULL;
            }
            fe->in_type_block = 0;
            return;
        }
        if (*cp == 0 || *cp == '\'') return; // blank / comment line
        if (fe->struct_def_inprogress) {
            const char * merr = ParseStructMember((unsigned char *)cp,
                                                  fe->struct_def_inprogress);
            if (merr) bc_set_error(cs, "%s", merr);
        }
        return;
    }

    /* If inside '!ASM block, accumulate lines until '!ENDASM */
    if (fe->asm_active) {
        const char * cp = p;
        source_skip_space(&cp);
        /* Check for line number prefix */
        if (isdigit((unsigned char)*cp)) {
            char * end = NULL;
            (void)strtol(cp, &end, 10);
            if (end != cp) {
                cp = end;
                source_skip_space(&cp);
            }
        }
        /* Check for '!ENDASM */
        if (*cp == '\'' && strncasecmp(cp, "'!ENDASM", 8) == 0) {
            fe->asm_active = 0;
            source_assemble_block(fe, cs);
            fe->asm_line_count = 0;
            source_asm_buf_free(fe);
            return;
        }
        /* Strip comment-only prefix if line starts with ' — it's ASM content */
        /* Accumulate the raw line content (after any ' prefix) */
        const char * content = cp;
        if (*content == '\'') content++; /* strip leading ' if present */
        if (fe->asm_line_count < ASM_MAX_LINES) {
            strncpy(fe->asm_lines[fe->asm_line_count], content, ASM_MAX_LINE_LEN - 1);
            fe->asm_lines[fe->asm_line_count][ASM_MAX_LINE_LEN - 1] = '\0';
            fe->asm_line_nos[fe->asm_line_count] = fe->line_no;
            fe->asm_line_count++;
        } else {
            bc_set_error(cs, "'!ASM block too large (max %d lines)", ASM_MAX_LINES);
        }
        return;
    }

    int explicit_line = 0;
    if (isdigit((unsigned char)*p)) {
        char * end = NULL;
        long n = strtol(p, &end, 10);
        if (end != p) {
            explicit_line = (int)n;
            p = end;
            source_skip_space(&p);
        }
    }

    if (source_line_empty_or_comment(p)) {
        /* Check for '!FAST compiler directive */
        const char * cp = p;
        source_skip_space(&cp);
        if (*cp == '\'' && strncasecmp(cp, "'!FAST", 6) == 0) {
            fe->fast_next_loop = 1;
        }
        /* Check for '!ASM compiler directive */
        if (*cp == '\'' && strncasecmp(cp, "'!ASM", 5) == 0 &&
            (cp[5] == '\0' || cp[5] == ' ' || cp[5] == '\t' || cp[5] == '\r' || cp[5] == '\n')) {
            if (source_asm_buf_alloc(fe) != 0) {
                bc_set_limit_error(cs, "Not enough memory for '!ASM buffer");
                return;
            }
            fe->asm_active = 1;
            fe->asm_line_count = 0;
            fe->asm_start_line = fe->line_no;
        }
        return;
    }

    int line_no = explicit_line > 0 ? explicit_line : fe->line_no;
    cs->current_line = line_no;
    source_link_stmt(cs);
    bc_crash_checkpoint(BC_CK_LINE_LINEMAP, "line: add_linemap");
    bc_add_linemap_entry(cs, (uint16_t)line_no, cs->code_len, explicit_line > 0);

    /* `name:` label definition at the start of the line. It points at the
     * line's marker, so a jump to it counts the statement as the
     * interpreter does. */
    source_skip_space(&p);
    source_try_register_label(cs, &p);

    bc_crash_checkpoint(BC_CK_LINE_EMIT_OP_LINE, "line: emit OP_LINE");
    source_emit_line_marker(cs, line_no);
    bc_crash_snapshot_cs(cs);

    int first_stmt = 1;
    while (*p && !cs->has_error) {
        bc_crash_checkpoint(BC_CK_LINE_STMT_LOOP, "line: stmt loop");
        source_skip_space(&p);
        if (*p == '\0' || *p == '\'') break;
        if (!first_stmt && *p != ':') source_emit_stmt_marker(cs);
        first_stmt = 0;

        const char * start = p;
        const char * kw_probe = p;
        int if_statement = source_keyword(&kw_probe, "IF");
        int in_string = 0;
        while (*p) {
            if (*p == '"') in_string = !in_string;
            if (!in_string && ((!if_statement && *p == ':') || *p == '\'')) break;
            p++;
        }

        char stmt[STRINGSIZE + 1];
        size_t len = (size_t)(p - start);
        if (len > STRINGSIZE) len = STRINGSIZE;
        memcpy(stmt, start, len);
        stmt[len] = '\0';
        bc_crash_checkpoint(BC_CK_LINE_STMT_CALL, "line: compile_statement");
        source_compile_stmt(fe, cs, stmt);
        bc_crash_checkpoint(BC_CK_LINE_STMT_DONE, "line: stmt returned");

        if (*p == ':') {
            p++;
            continue;
        }
        break;
    }
}

static void source_skip_parenthesized(const char ** pp) {
    const char * p = *pp;
    if (*p != '(') return;

    int depth = 0;
    int in_string = 0;
    while (*p) {
        if (*p == '"') {
            in_string = !in_string;
        } else if (!in_string) {
            if (*p == '(')
                depth++;
            else if (*p == ')') {
                depth--;
                if (depth == 0) {
                    p++;
                    break;
                }
            }
        }
        p++;
    }
    *pp = p;
}

/* Predeclare-pass parameter scan: fill a subfun's parameter metadata (count,
 * types, array/byval flags) WITHOUT allocating locals or emitting code, so a
 * forward call (callee defined later) can still make the by-reference decision.
 * Mirrors source_parse_params' parsing; the main compile pass re-parses
 * identically when it reaches the body. */
static int source_predeclare_params(BCCompiler * cs, const char * p, int sf_idx) {
    int nparams = 0;
    source_skip_space(&p);
    int has_parens = (*p == '(');
    if (has_parens)
        p++;
    else if (*p == '\0' || *p == '\'' || *p == ':')
        return 0;

    while (1) {
        source_skip_space(&p);
        if (has_parens && *p == ')') break;
        if (!has_parens && (*p == '\0' || *p == '\'' || *p == ':')) break;

        int is_byval = 0;
        if (source_keyword(&p, "BYVAL")) {
            is_byval = 1;
            source_skip_space(&p);
        } else if (source_keyword(&p, "BYREF")) {
            source_skip_space(&p);
        }

        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t ptype = 0;
        if (!source_parse_varname(&p, name, &name_len, &ptype)) break;

        int is_array = 0;
        source_skip_space(&p);
        if (*p == '(') {
            const char * q = p + 1;
            source_skip_space(&q);
            if (*q == ')') {
                is_array = 1;
                p = q + 1;
            }
        }

        uint8_t as_type = source_parse_as_type_clause(&p);
        if (as_type != 0) ptype = as_type;
        if (ptype == 0) ptype = cs->prog_default_type ? cs->prog_default_type : T_NBR; // (NONE: the SUB's compile says so)

        if (nparams < BC_MAX_PARAMS) {
            cs->subfuns[sf_idx].param_types[nparams] = ptype;
            cs->subfuns[sf_idx].param_is_array[nparams] = (uint8_t)is_array;
            cs->subfuns[sf_idx].param_is_byval[nparams] = (uint8_t)is_byval;
        }
        nparams++;

        source_skip_space(&p);
        if (*p == ',') {
            p++;
            continue;
        }
        break;
    }
    return nparams;
}

static void source_predeclare_line(BCCompiler * cs, const char * line, int line_no) {
    const char * p = line;
    source_skip_space(&p);

    if (isdigit((unsigned char)*p)) {
        char * end = NULL;
        (void)strtol(p, &end, 10);
        if (end != p) {
            p = end;
            source_skip_space(&p);
        }
    }
    if (source_line_empty_or_comment(p)) return;

    cs->current_line = line_no;
    if (source_keyword(&p, "SUB")) {
        source_skip_space(&p);
        const char * name_start = p;
        source_check_subfun_name(cs, p);
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t type = 0;
        if (source_parse_varname(&p, name, &name_len, &type) && type == 0) {
            /* Phase 7: subs with any `As <struct>` parameter are owned by the
             * interpreter — don't register here, so the statement dispatcher
             * drops calls through to the OP_BRIDGE_CMD fallback. */
            /* Phase 7: subs with `As <struct>` params are interpreter-owned,
             * but we still register them so source_compile_statement's
             * early-bridge scan can detect `.bridged` and route the whole
             * line through OP_BRIDGE_CMD. */
            int has_struct = source_params_contain_struct(p);
            int sf = source_get_or_create_subfun(cs, name_start, name_len, 0);
            if (sf >= 0) {
                if (has_struct)
                    cs->subfuns[sf].bridged = 1;
                else
                    cs->subfuns[sf].nparams = (uint8_t)source_predeclare_params(cs, p, sf);
            }
        }
        return;
    }

    if (source_keyword(&p, "FUNCTION")) {
        source_skip_space(&p);
        const char * name_start = p;
        source_check_subfun_name(cs, p);
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t ret_type = 0;
        if (!source_parse_varname(&p, name, &name_len, &ret_type)) return;

        int has_suffix = (ret_type != 0);
        int sf_name_len = has_suffix ? name_len - 1 : name_len;
        if (ret_type == 0) ret_type = cs->prog_default_type ? cs->prog_default_type : T_NBR;

        /* Phase 6/7: functions whose params or return type involve a struct
         * are interpreter-owned, but still register with .bridged = 1 so
         * source_compile_statement's early-bridge check can see them and
         * bridge the enclosing line. */
        int has_struct_param = source_params_contain_struct(p);
        const char * param_start = p;
        source_skip_space(&p);
        if (*p == '(') source_skip_parenthesized(&p);
        uint8_t as_type = source_parse_as_type_clause(&p);
        if (as_type != 0 && !has_suffix) ret_type = as_type;

        int sf = source_get_or_create_subfun(cs, name_start, sf_name_len, ret_type);
        if (sf >= 0) {
            cs->subfuns[sf].suffix = has_suffix ? ret_type : 0;
            if (has_struct_param || ret_type == T_STRUCT)
                cs->subfuns[sf].bridged = 1;
            else
                cs->subfuns[sf].nparams = (uint8_t)source_predeclare_params(cs, param_start, sf);
        }
    }
}

static void source_update_continuation_setting(const char * line, unsigned char * continuation) {
    const char * p = line;

    if (!continuation) return;
    source_skip_space(&p);
    if (isdigit((unsigned char)*p)) {
        char * end = NULL;
        (void)strtol(p, &end, 10);
        if (end != p) {
            p = end;
            source_skip_space(&p);
        }
    }
    if (!source_keyword(&p, "OPTION")) return;
    source_skip_space(&p);
    if (!source_keyword(&p, "CONTINUATION")) return;
    source_skip_space(&p);
    if (!source_keyword(&p, "LINES")) return;
    source_skip_space(&p);
    if (source_keyword(&p, "ON") || source_keyword(&p, "ENABLE")) {
        *continuation = '_';
    } else if (source_keyword(&p, "OFF") || source_keyword(&p, "DISABLE")) {
        *continuation = 0;
    }
}

static int source_read_logical_line(const char ** pp, char * line, size_t line_cap,
                                    int * physical_line_io, int * line_no_out,
                                    unsigned char * continuation, int * too_long) {
    const char * p = *pp;
    size_t out_len = 0;
    if (too_long) *too_long = 0;
    int line_no = *physical_line_io;

    if (*p == '\0') return 0;
    line[0] = '\0';

    while (*p) {
        const char * start = p;
        size_t len;
        while (*p && *p != '\n' && *p != '\r') p++;
        len = (size_t)(p - start);
        if (out_len + len >= MAXSTRLEN && too_long) *too_long = 1; // the interpreter's loader refuses it
        if (out_len + len > line_cap - 1) len = (line_cap - 1) - out_len;
        /* the interpreter's tokeniser keeps only printable 7-bit characters,
         * string literals included; the compiler reads the same text */
        for (size_t k = 0; k < len; k++) {
            char c = (char)(start[k] & 0x7f);
            line[out_len + k] = (c < ' ' || c == 0x7f) ? ' ' : c;
        }
        out_len += len;
        line[out_len] = '\0';

        if (*p == '\r' && p[1] == '\n')
            p += 2;
        else if (*p == '\n' || *p == '\r')
            p++;

        (*physical_line_io)++;
        if (*continuation && out_len >= 2 &&
            line[out_len - 2] == ' ' && line[out_len - 1] == *continuation) {
            out_len -= 2;
            line[out_len] = '\0';
            continue;
        }
        break;
    }

    *pp = p;
    *line_no_out = line_no;
    source_update_continuation_setting(line, continuation);
    return 1;
}

// Phase 7 helper: scan the program for `TYPE … END TYPE` blocks and populate
// g_structtbl BEFORE source_predeclare_subfuns runs.  Without this pass,
// predeclare can't tell a SUB/FUN apart from one whose `As <struct>` param
// makes it interpreter-owned, and call sites emit OP_CALL_SUB for a sub
// whose body we later flag `.bridged`.  Mirrors source_compile_line's TYPE
// block handling but without any bytecode emission.
static void source_prescan_types(BCCompiler * cs, const char * source) {
    (void)cs;
    int physical_line = 1;
    int line_no = 1;
    unsigned char continuation = 0;
    const char * p = source;
    char line[STRINGSIZE + 1];
    struct s_structdef * sd = NULL;
    int in_asm = 0;

    while (source_read_logical_line(&p, line, sizeof(line), &physical_line, &line_no, &continuation, NULL)) {
        const char * lp = line;
        source_skip_space(&lp);
        if (isdigit((unsigned char)*lp)) {
            char * end = NULL;
            (void)strtol(lp, &end, 10);
            if (end != lp) {
                lp = end;
                source_skip_space(&lp);
            }
        }
        if (in_asm) {
            if (*lp == '\'' && strncasecmp(lp, "'!ENDASM", 8) == 0) in_asm = 0;
            continue;
        }
        if (*lp == '\'' && strncasecmp(lp, "'!ASM", 5) == 0 &&
            (lp[5] == '\0' || lp[5] == ' ' || lp[5] == '\t' || lp[5] == '\r' || lp[5] == '\n')) {
            in_asm = 1;
            continue;
        }

        if (sd) {
            if (strncasecmp(lp, "END TYPE", 8) == 0 && !isnamechar((unsigned char)lp[8])) {
                if (sd->num_members > 0 && g_structcnt < MAX_STRUCT_TYPES) {
                    int align = GetStructAlignment(sd);
                    if (align > 1 && (sd->total_size % align) != 0)
                        sd->total_size = ((sd->total_size + align - 1) / align) * align;
                    g_structtbl[g_structcnt++] = sd;
                } else {
                    FreeMemory((unsigned char *)sd);
                }
                sd = NULL;
                continue;
            }
            if (*lp == 0 || *lp == '\'') continue;
            (void)ParseStructMember((unsigned char *)lp, sd);
            continue;
        }

        if (strncasecmp(lp, "TYPE", 4) == 0 && !isnamechar((unsigned char)lp[4])) {
            const char * tp = lp + 4;
            source_skip_space(&tp);
            unsigned char tname[MAXVARLEN + 1];
            int tlen = 0;
            while (isnamechar((unsigned char)*tp) && tlen < MAXVARLEN) {
                tname[tlen++] = (unsigned char)mytoupper(*tp);
                tp++;
            }
            tname[tlen] = 0;
            if (tlen == 0) continue;
            if (FindStructType(tname) >= 0) continue; // already registered
            if (g_structcnt >= MAX_STRUCT_TYPES) continue;
            sd = (struct s_structdef *)GetMemory(sizeof(struct s_structdef));
            memset(sd, 0, sizeof(*sd));
            memcpy(sd->name, tname, tlen + 1);
        }
    }
    if (sd) FreeMemory((unsigned char *)sd);
}

/* Phase 8 helper: does this LOCAL/STATIC declarator line have an `AS <name>`
 * clause where <name> resolves to a registered struct type?  Returns 1 if so.
 * Walks identifier-shaped tokens, skipping quoted strings and tail comments,
 * so spurious hits inside `"AS Point"` string literals are ignored. */
static int source_local_line_has_struct_as(const char * line) {
    const char * p = line;
    int in_str = 0;
    while (*p && *p != '\'') {
        if (*p == '"') {
            in_str = !in_str;
            p++;
            continue;
        }
        if (in_str) {
            p++;
            continue;
        }
        if (!isnamestart((unsigned char)*p)) {
            p++;
            continue;
        }
        const char * ns = p;
        while (isnamechar((unsigned char)*p)) p++;
        int nlen = (int)(p - ns);
        if (nlen == 2 && (ns[0] | 0x20) == 'a' && (ns[1] | 0x20) == 's') {
            source_skip_space(&p);
            if (isnamestart((unsigned char)*p)) {
                unsigned char tname[MAXVARLEN + 1];
                int tl = 0;
                while (isnamechar((unsigned char)*p) && tl < MAXVARLEN) {
                    tname[tl++] = (unsigned char)mytoupper(*p);
                    p++;
                }
                tname[tl] = 0;
                if (FindStructType(tname) >= 0) return 1;
            }
        }
    }
    return 0;
}

/* Where the statement at p ends: at a ':' or a comment outside quotes and
 * brackets, or at the end of the line. */
static const char * source_decl_statement_end(const char * p) {
    int depth = 0, in_str = 0;
    for (; *p; p++) {
        if (*p == '"')
            in_str = !in_str;
        else if (in_str)
            continue;
        else if (*p == '(')
            depth++;
        else if (*p == ')' && depth > 0)
            depth--;
        else if (depth == 0 && (*p == ':' || *p == '\''))
            break;
    }
    return p;
}

/* p past the brackets, the string or the character it is at */
static const char * source_decl_skip_item(const char * p) {
    if (*p == '"') {
        p++;
        while (*p && *p != '"') p++;
        return *p ? p + 1 : p;
    }
    if (*p == '(') {
        int depth = 0;
        do {
            if (*p == '"')
                p = source_decl_skip_item(p) - 1;
            else if (*p == '(')
                depth++;
            else if (*p == ')')
                depth--;
            p++;
        } while (*p && depth > 0);
        return p;
    }
    return p + 1;
}

/* The names one DIM statement (after DIM, up to end) declares, of type
 * dflt when nothing gives them one */
static void source_declare_dim_list(BCCompiler * cs, const char * p, const char * end, uint8_t dflt) {
    uint8_t forced = 0;
    source_skip_space(&p);
    if (source_keyword(&p, "INTEGER"))
        forced = T_INT;
    else if (source_keyword(&p, "FLOAT"))
        forced = T_NBR;
    else if (source_keyword(&p, "STRING"))
        forced = T_STR;
    while (p < end && !cs->has_error) {
        char name[MAXVARLEN + 1];
        int name_len = 0;
        uint8_t suffix = 0;
        source_skip_space(&p);
        if (!source_parse_varname(&p, name, &name_len, &suffix)) return;
        source_skip_space(&p);
        int is_array = 0, ndims = 0;
        if (*p == '(') {
            const char * q = p + 1;
            source_skip_space(&q);
            if (*q == ')') return; // (an empty array is a parameter's: DIM says so when it runs)
            is_array = 1;
            ndims = 1;
            int depth = 0;
            const char * e = source_decl_skip_item(p);
            for (q = p + 1; q < e - 1; q++) {
                if (*q == '"')
                    q = source_decl_skip_item(q) - 1;
                else if (*q == '(')
                    depth++;
                else if (*q == ')')
                    depth--;
                else if (*q == ',' && depth == 0)
                    ndims++;
            }
            p = e;
        }
        /* the AS clause, before or after a LENGTH */
        uint8_t as_type = 0;
        int sidx = -1;
        while (p < end && *p != ',' && *p != '=') {
            source_skip_space(&p);
            const char * q = p;
            if (source_keyword(&q, "AS")) {
                as_type = source_parse_as_type_clause_ex(&p, &sidx);
                if (!as_type) p = q;
                continue;
            }
            p = source_decl_skip_item(p);
        }
        uint8_t type = suffix ? suffix : as_type ? as_type
                                     : forced    ? forced
                                                 : dflt;
        uint16_t slot = source_declare_global(cs, name, name_len, type, as_type != 0 || forced != 0, is_array, 1);
        if (slot != 0xFFFF && type == T_STRUCT) {
            cs->slots[slot].struct_idx = (int16_t)sidx;
            cs->slots[slot].ndims = (uint8_t)ndims;
        }
        /* past any initial value, to the next name */
        while (p < end && *p != ',') p = source_decl_skip_item(p);
        if (p < end) p++;
    }
}

/* Before the program compiles, in one pass over it:
 *  - The main program's DIMs declare their globals. A SUB or FUNCTION
 *    earlier in the source runs after them, and compiles its uses of them
 *    with the type they declare.
 *  - The program's OPTION DEFAULT is found. SUBs and FUNCTIONs run after it:
 *    their parameters, return types and the variables they make take its
 *    type. One that sets another type, or is in a SUB or FUNCTION, cannot
 *    be compiled. */
static void source_declare_pass(BCCompiler * cs, const char * source) {
    int physical_line = 1;
    int line_no = 1;
    unsigned char continuation = 0;
    const char * src = source;
    char line[STRINGSIZE + 1];
    int in_asm = 0, in_type = 0, in_sub = 0, seen_default = 0;
    uint8_t dflt = T_NBR;

    while (!cs->has_error &&
           source_read_logical_line(&src, line, sizeof(line), &physical_line, &line_no, &continuation, NULL)) {
        cs->current_line = (uint16_t)line_no;
        const char * p = line;
        source_skip_space(&p);
        if (isdigit((unsigned char)*p)) {
            while (isdigit((unsigned char)*p)) p++;
            source_skip_space(&p);
        }
        if (in_asm) {
            if (strncasecmp(p, "'!ENDASM", 8) == 0) in_asm = 0;
            continue;
        }
        if (strncasecmp(p, "'!ASM", 5) == 0 && !isnamechar((unsigned char)p[5])) {
            in_asm = 1;
            continue;
        }
        while (*p && !cs->has_error) {
            source_skip_space(&p);
            if (source_line_empty_or_comment(p)) break;
            const char * end = source_decl_statement_end(p);
            const char * q = p;
            if (in_type) {
                if (source_keyword(&q, "END")) {
                    source_skip_space(&q);
                    if (source_keyword(&q, "TYPE")) in_type = 0;
                }
            } else if (source_keyword(&q, "TYPE") || source_keyword(&q, "SUB") || source_keyword(&q, "FUNCTION")) {
                source_skip_space(&q);
                if (isnamestart((unsigned char)*q)) {
                    if (toupper((unsigned char)*p) == 'T')
                        in_type = 1;
                    else
                        in_sub = 1;
                }
            } else if (source_keyword(&q, "END")) {
                source_skip_space(&q);
                if (source_keyword(&q, "SUB") || source_keyword(&q, "FUNCTION")) in_sub = 0;
            } else if (source_keyword(&q, "OPTION")) {
                source_skip_space(&q);
                int t = source_keyword(&q, "DEFAULT") ? source_option_default_word(q) : -1;
                if (t >= 0) {
                    if (in_sub || (seen_default && t != cs->prog_default_type)) {
                        bc_set_error(cs, "OPTION DEFAULT changes the default type");
                        break;
                    }
                    seen_default = 1;
                    cs->prog_default_type = (uint8_t)t;
                    dflt = (uint8_t)t;
                }
            } else if (!in_sub && source_keyword(&q, "DIM")) {
                source_declare_dim_list(cs, q, end, dflt);
            }
            p = end;
            if (*p != ':') break;
            p++;
        }
    }
    if (!cs->has_error) cs->current_line = 0;
}

static void source_predeclare_subfuns(BCCompiler * cs, const char * source) {
    int physical_line = 1;
    int line_no = 1;
    unsigned char continuation = 0;
    const char * p = source;
    char line[STRINGSIZE + 1];
    int in_asm = 0;
    /* Phase 8: track the enclosing SUB/FUNCTION across lines.  A body-level
     * `LOCAL … AS <struct>` (or STATIC) can't be compiled natively — the VM
     * frame only knows scalar slots — so we mark the sub bridged here, and
     * source_compile_statement routes any call to it through OP_BRIDGE_CMD. */
    int current_sf = -1;

    while (!cs->has_error &&
           source_read_logical_line(&p, line, sizeof(line), &physical_line, &line_no, &continuation, NULL)) {
        /* Skip lines inside '!ASM blocks */
        const char * lp = line;
        source_skip_space(&lp);
        /* Skip line number prefix */
        if (isdigit((unsigned char)*lp)) {
            char * end = NULL;
            (void)strtol(lp, &end, 10);
            if (end != lp) {
                lp = end;
                source_skip_space(&lp);
            }
        }
        if (in_asm) {
            if (*lp == '\'' && strncasecmp(lp, "'!ENDASM", 8) == 0)
                in_asm = 0;
            continue;
        }
        if (*lp == '\'' && strncasecmp(lp, "'!ASM", 5) == 0 &&
            (lp[5] == '\0' || lp[5] == ' ' || lp[5] == '\t' || lp[5] == '\r' || lp[5] == '\n')) {
            in_asm = 1;
            continue;
        }
        source_predeclare_line(cs, line, line_no);

        /* Phase 8 body-scan: update current_sf on SUB/FUNCTION boundaries and
         * mark the sub bridged when its body declares a struct-typed LOCAL. */
        if (strncasecmp(lp, "SUB", 3) == 0 && !isnamechar((unsigned char)lp[3])) {
            const char * np = lp + 3;
            source_skip_space(&np);
            const char * ns = np;
            char sn[MAXVARLEN + 1];
            int snl = 0;
            uint8_t stype = 0;
            current_sf = (source_parse_varname(&np, sn, &snl, &stype) && stype == 0)
                             ? bc_find_subfun(cs, ns, snl)
                             : -1;
            continue;
        }
        if (strncasecmp(lp, "FUNCTION", 8) == 0 && !isnamechar((unsigned char)lp[8])) {
            const char * np = lp + 8;
            source_skip_space(&np);
            const char * ns = np;
            char sn[MAXVARLEN + 1];
            int snl = 0;
            uint8_t stype = 0;
            if (source_parse_varname(&np, sn, &snl, &stype)) {
                int match_len = (stype != 0) ? snl - 1 : snl;
                current_sf = bc_find_subfun(cs, ns, match_len);
            } else {
                current_sf = -1;
            }
            continue;
        }
        if ((strncasecmp(lp, "END SUB", 7) == 0 && !isnamechar((unsigned char)lp[7])) ||
            (strncasecmp(lp, "END FUNCTION", 12) == 0 && !isnamechar((unsigned char)lp[12]))) {
            current_sf = -1;
            continue;
        }
        if (current_sf < 0 || cs->subfuns[current_sf].bridged) continue;

        int is_local = (strncasecmp(lp, "LOCAL", 5) == 0 && !isnamechar((unsigned char)lp[5]));
        int is_static = (strncasecmp(lp, "STATIC", 6) == 0 && !isnamechar((unsigned char)lp[6]));
        if (is_local || is_static) {
            const char * decls = lp + (is_local ? 5 : 6);
            if (source_local_line_has_struct_as(decls)) {
                cs->subfuns[current_sf].bridged = 1;
                continue;
            }
        }

        /* If the body uses `#<varname>` for any file op, the
         * statement-level early bridge in source_compile_statement
         * tokenises the line and hands it to the interpreter — but
         * the interpreter looks variables up by name and can't
         * see VM-frame locals. Bridge the whole sub instead so the
         * interp can run it natively against its own locals. Cheap
         * substring scan; false positives just bridge a sub
         * unnecessarily, doesn't affect correctness. */
        {
            const char * q = lp;
            int in_str = 0;
            while (*q && *q != '\n') {
                if (*q == '"') in_str = !in_str;
                if (!in_str && *q == '\'') break;
                if (!in_str && *q == '#') {
                    const char * r = q + 1;
                    while (*r == ' ' || *r == '\t') r++;
                    if (*r && !isdigit((unsigned char)*r)) {
                        cs->subfuns[current_sf].bridged = 1;
                        break;
                    }
                }
                q++;
            }
        }
    }
}

/* Phase 11/13: detect whether the program uses any STRUCT subcommand in
 * `wanted` (NULL-terminated list of uppercase names).  Substring scan — both
 * tokens are unique enough that false positives in comments/strings only
 * cause a bit of extra bridging, not incorrect behaviour. */
static int source_program_uses_struct_subcmd(const char * source, const char * const * wanted) {
    const char * p = source;
    while (*p) {
        if ((*p == 's' || *p == 'S') &&
            strncasecmp(p, "STRUCT", 6) == 0 &&
            (p == source || !isnamechar((unsigned char)p[-1])) &&
            !isnamechar((unsigned char)p[6])) {
            const char * q = p + 6;
            while (*q == ' ' || *q == '\t') q++;
            for (const char * const * w = wanted; *w; w++) {
                int wl = (int)strlen(*w);
                if (strncasecmp(q, *w, wl) == 0 && !isnamechar((unsigned char)q[wl]))
                    return 1;
            }
        }
        p++;
    }
    return 0;
}

static int source_program_uses_struct_extract_insert(const char * source) {
    static const char * const wanted[] = {"EXTRACT", "INSERT", NULL};
    return source_program_uses_struct_subcmd(source, wanted);
}

/* The line of the main program's first DIM naming name (as a whole word,
 * suffix or not), or 0. */
static int source_dim_line(const char * source, const char * name) {
    uint8_t suffix;
    const int nl = bc_name_base(name, (int)strlen(name), &suffix);
    int physical_line = 1, line_no = 1;
    unsigned char continuation = 0;
    const char * src = source;
    char line[STRINGSIZE + 1];
    while (source_read_logical_line(&src, line, sizeof(line), &physical_line, &line_no, &continuation, NULL)) {
        const char * q = line;
        source_skip_space(&q);
        if (!source_keyword(&q, "DIM")) continue;
        for (const char * w = q; *w; w++) {
            if ((w == line || !isnamechar((unsigned char)w[-1])) && strncasecmp(w, name, (size_t)nl) == 0 &&
                !isnamechar((unsigned char)w[nl]))
                return line_no;
        }
    }
    return 0;
}

static int bc_compile_source_body(BCCompiler * cs, const char * source, const char * source_name) {
    BCSourceFrontend fe;
    memset(&fe, 0, sizeof(fe));
    (void)source_name;
    fe.line_no = 1;

    bc_crash_checkpoint(BC_CK_COMPILE_PREDECLARE, "predeclare subfuns");
    /* Populate g_structtbl up front so predeclare can recognise
     * `SUB foo(p As Point)` as interpreter-owned before the main compile
     * pass reaches either the TYPE block or the SUB body. */
    source_prescan_types(cs, source);
    source_declare_pass(cs, source);
    source_predeclare_subfuns(cs, source);
    if (!cs->has_error) {
        int clash = bc_check_global_names(cs);
        if (clash >= 0) cs->error_line = (uint16_t)source_dim_line(source, cs->slots[clash].name);
    }
    cs->stmt_markers = (uint8_t)source_program_needs_line_markers(source);
    fe.uses_struct_extract_insert = source_program_uses_struct_extract_insert(source);
    if (cs->has_error) {
        source_asm_buf_free(&fe);
        return -1;
    }

    const char * p = source;
    int physical_line = 1;
    unsigned char continuation = 0;
    while (!cs->has_error) {
        char line[STRINGSIZE + 1];
        int too_long;
        if (!source_read_logical_line(&p, line, sizeof(line), &physical_line, &fe.line_no, &continuation, &too_long))
            break;
        if (too_long) {
            cs->current_line = fe.line_no;
            bc_set_error(cs, "Line is too long");
            break;
        }
        /* Per-line checkpoint so a crash points to the logical line being compiled. */
        char _ck_lbl[32];
        snprintf(_ck_lbl, sizeof(_ck_lbl), "compile line %d", fe.line_no);
        bc_crash_checkpoint(BC_CK_COMPILE_LINE, _ck_lbl);
        source_compile_line(&fe, cs, line);
    }

    if (cs->has_error) {
        if (cs->error_line == 0) cs->error_line = fe.line_no;
        source_asm_buf_free(&fe);
        return -1;
    }

    bc_crash_checkpoint(BC_CK_COMPILE_EMIT_END, "emit OP_END");
    source_link_stmt(cs);
    cs->lines_end = cs->code_len;
    source_emit_end(cs);
    bc_crash_checkpoint(BC_CK_COMPILE_FIXUPS, "resolve fixups");
    bc_resolve_fixups(cs);
    bc_crash_checkpoint(BC_CK_COMPILE_DONE, "compile done");
    source_asm_buf_free(&fe); /* no-op if never allocated */
    return cs->has_error ? -1 : 0;
}

int bc_compile_source(BCCompiler * cs, const char * source, const char * source_name) {
    source_active_cs = cs;
    int r = bc_compile_source_body(cs, source, source_name);
    source_active_cs = NULL;
    return r;
}
