#include "codegen.h"
#include "stdlib.h"
#include "typecheck.h"
#include <stdlib.h>
#include <string.h>

char *mangle_name(const char *name) {
    size_t n = strlen(name);
    char *out = tibyan_xmalloc(5 + n * 2 + 1);
    memcpy(out, "tbn_", 4);
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        out[4 + i * 2] = hex[c >> 4];
        out[4 + i * 2 + 1] = hex[c & 15];
    }
    out[4 + n * 2] = 0;
    return out;
}

static const char *c_type(Type t) {
    switch (t) {
    case TY_INT: return "int64_t";
    case TY_DOUBLE: return "double";
    case TY_BOOL: return "bool";
    case TY_STRING: return "TbnString *";
    case TY_LIST: return "TbnList *";
    case TY_MAP: return "TbnMap *";
    case TY_ANY: return "TbnValue";
    default: return "void";
    }
}
static bool is_arc(Type t) {
    return t == TY_STRING || t == TY_LIST || t == TY_ANY || t == TY_MAP;
}
static bool needs_release(Type t) { return is_arc(t) || t == TY_STRUCT; }
static char *c_type_named(Type t, const char *tn) {
    if (t == TY_STRUCT && tn) {
        char *m = mangle_name(tn);
        char *out = tibyan_xmalloc(strlen(m) + 16);
        snprintf(out, strlen(m) + 16, "struct %s", m);
        tibyan_xfree(m);
        return out;
    }
    return tibyan_xstrdup(c_type(t));
}
static StructDecl *find_struct_cg(const char *name) {
    extern Program *tibyan_cg_prog;
    if (!name || !tibyan_cg_prog) return NULL;
    for (StructDecl *sd = tibyan_cg_prog->structs; sd; sd = sd->next)
        if (strcmp(sd->name, name) == 0) return sd;
    return NULL;
}

Program *tibyan_cg_prog = NULL;
static Program *G;
static FILE *O;
static int indent_level;
static int tmp_counter;

static void ind(void) { for (int i = 0; i < indent_level; i++) fputs("    ", O); }

/* ARC scope tracking: variables to release at block/function exit */
typedef struct ScopeVar {
    char *name; Type type; char *type_name; struct ScopeVar *next;
} ScopeVar;
static ScopeVar *scope_vars = NULL;
static int scope_depths[64];
static int scope_sp = 0;
static int pool_mark_id = 0;

static void scope_push(void) {
    int n = 0;
    for (ScopeVar *v = scope_vars; v; v = v->next) n++;
    scope_depths[scope_sp++] = n;
}
static void scope_add_named(const char *name, Type type, const char *tn) {
    if (!needs_release(type)) return;
    ScopeVar *v = tibyan_xmalloc(sizeof *v);
    v->name = tibyan_xstrdup(name); v->type = type;
    v->type_name = tn ? tibyan_xstrdup(tn) : NULL;
    v->next = scope_vars;
    scope_vars = v;
}
static void scope_add(const char *name, Type type) {
    scope_add_named(name, type, NULL);
}
static int scope_count(void) {
    int n = 0;
    for (ScopeVar *v = scope_vars; v; v = v->next) n++;
    return n;
}
static void gen_string_literal(const char *s);
/* loop/switch contexts for كسر/استمر */
typedef struct {
    int scope_target; /* release vars above this count */
    int mark;
    int try_depth;
    bool is_switch;
    int label_id; /* >=0: break via goto (string switch) */
} LoopCtx;
static LoopCtx loop_stack[64];
static int loop_sp = 0;
static int try_depth = 0;
static const char *cur_ret_type_name = NULL;
static const char *cur_func_name = "الرئيسية";
/* موقع المصدر قبل كل جملة: خطأ التشغيل يعرف الملف والسطر والدالة */
static void gen_set_loc(const char *file, int line) {
    ind(); fputs("tbn_set_loc(", O);
    gen_string_literal(file ? file : "?");
    fprintf(O, ", %d, ", line > 0 ? line : 1);
    gen_string_literal(cur_func_name);
    fputs(");\n", O);
}
static void gen_release_var(ScopeVar *v) {
    char *m = mangle_name(v->name);
    ind();
    if (v->type == TY_STRING) fprintf(O, "tbn_str_release(%s);\n", m);
    else if (v->type == TY_LIST) fprintf(O, "tbn_list_release(%s);\n", m);
    else if (v->type == TY_MAP) fprintf(O, "tbn_map_release(%s);\n", m);
    else if (v->type == TY_STRUCT) {
        char *sm = mangle_name(v->type_name);
        fprintf(O, "tbn_release_%s(%s);\n", sm, m);
        tibyan_xfree(sm);
    } else fprintf(O, "tbn_value_release(%s);\n", m);
    tibyan_xfree(m);
}
static void scope_pop_release(void) {
    int target = scope_depths[--scope_sp];
    int n = 0;
    for (ScopeVar *v = scope_vars; v; v = v->next) n++;
    while (n > target) {
        ScopeVar *v = scope_vars;
        gen_release_var(v);
        scope_vars = v->next;
        tibyan_xfree(v->name); tibyan_xfree(v->type_name); tibyan_xfree(v);
        n--;
    }
}
static void release_all_scopes(void) {
    for (ScopeVar *v = scope_vars; v; v = v->next) gen_release_var(v);
}
static void release_above(int target) {
    int n = scope_count() - target;
    ScopeVar *v = scope_vars;
    while (n-- > 0 && v) { gen_release_var(v); v = v->next; }
}
static void gen_try_pops(int target) {
    for (int i = try_depth; i > target; i--) {
        ind(); fputs("tbn_try_pop();\n", O);
    }
}

static void gen_expr(Expr *e);
static bool expr_owned(Expr *e) {
    /* result is a fresh ARC object registered in the pool by gen_expr */
    return is_arc(e->type) && e->kind != EX_VAR;
}
static void gen_string_literal(const char *s);
static void gen_expr_as(Expr *e, Type want) {
    if (want == TY_ANY && e->type == TY_STRUCT) {
        /* حزم البنية قاموسًا بحقولها */
        StructDecl *sd = find_struct_cg(e->type_name);
        int id = tmp_counter++;
        char *ct = c_type_named(TY_STRUCT, e->type_name);
        fprintf(O, "tbn_val_map(({ TbnMap *__m%d = tbn_map_new(); %s __sv%d = ",
                id, ct, id);
        tibyan_xfree(ct);
        gen_expr(e);
        fputs(";", O);
        if (sd) for (size_t i = 0; i < sd->nfields; i++) {
            char *fm = mangle_name(sd->fields[i].name);
            fprintf(O, " { TbnString *__k = tbn_str_new(");
            gen_string_literal(sd->fields[i].name);
            fprintf(O, "); tbn_map_set(__m%d, __k, ", id);
            const char *fn = sd->fields[i].type == TY_INT ? "tbn_val_int" :
                             sd->fields[i].type == TY_DOUBLE ? "tbn_val_double" :
                             sd->fields[i].type == TY_BOOL ? "tbn_val_bool" :
                             sd->fields[i].type == TY_STRING ? "tbn_val_str" :
                             sd->fields[i].type == TY_MAP ? "tbn_val_map" :
                             sd->fields[i].type == TY_ANY ? "" : "tbn_val_list";
            if (fn[0]) fprintf(O, "%s(__sv%d.%s)", fn, id, fm);
            else fprintf(O, "__sv%d.%s", id, fm);
            fputs("); tbn_str_release(__k); }", O);
            tibyan_xfree(fm);
        }
        fprintf(O, " __m%d; }))", id);
    } else if (want == TY_ANY && e->type != TY_ANY) {
        const char *fn = e->type == TY_INT ? "tbn_val_int" :
                         e->type == TY_DOUBLE ? "tbn_val_double" :
                         e->type == TY_BOOL ? "tbn_val_bool" :
                         e->type == TY_STRING ? "tbn_val_str" :
                         e->type == TY_MAP ? "tbn_val_map" : "tbn_val_list";
        fprintf(O, "%s(", fn);
        gen_expr(e);
        fputc(')', O);
    } else if (e->type == TY_ANY && want != TY_ANY) {
        const char *fn = want == TY_INT ? "tbn_unbox_int" :
                         want == TY_DOUBLE ? "tbn_unbox_double" :
                         want == TY_BOOL ? "tbn_unbox_bool" :
                         want == TY_STRING ? "tbn_unbox_str" :
                         want == TY_MAP ? "tbn_unbox_map" : "tbn_unbox_list";
        fprintf(O, "%s(", fn);
        gen_expr(e);
        fputc(')', O);
    } else if (want == TY_DOUBLE && e->type == TY_INT) {
        fputs("((double)(", O); gen_expr(e); fputs("))", O);
    } else gen_expr(e);
}
static void gen_expr_owned_named(Expr *e, Type want, const char *tn);
/* ARC result the receiver will own. Always retain: the pool drain after
   the statement drops the temporary reference, leaving the receiver's. */
static void gen_expr_owned_named(Expr *e, Type want, const char *tn) {
    if (want == TY_STRUCT) {
        /* بنية من متغير/حقل مستعارة فتحتاج احتجازًا، أما البناء
           المباشر ونداء الدالة فينقلان الملكية كما هي بلا احتجاز
           إضافي يسرّب حقولها */
        if (e->kind == EX_VAR || e->kind == EX_FIELD) {
            char *sm = mangle_name(tn);
            fprintf(O, "tbn_retain_%s(", sm);
            tibyan_xfree(sm);
            gen_expr(e);
            fputc(')', O);
        } else gen_expr(e);
        return;
    }
    if (is_arc(want)) {
        const char *fn = want == TY_STRING ? "tbn_str_retain" :
                         want == TY_LIST ? "tbn_list_retain" :
                         want == TY_MAP ? "tbn_map_retain" : "tbn_value_retain_copy";
        fprintf(O, "%s(", fn);
        gen_expr_as(e, want);
        fputc(')', O);
        return;
    }
    gen_expr_as(e, want);
}
static void gen_expr_owned(Expr *e, Type want) {
    gen_expr_owned_named(e, want, e->type_name);
}

static void gen_string_literal(const char *s) {
    fputc('"', O);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '"' || *p == '\\') fprintf(O, "\\%c", *p);
        else if (*p == '\n') fputs("\\n", O);
        else if (*p == '\t') fputs("\\t", O);
        else fputc(*p, O);
    }
    fputc('"', O);
}

static void gen_call_args(Expr *e, const Type *ptypes, bool callee_owns) {
    for (size_t i = 0; i < e->nargs; i++) {
        if (i) fputs(", ", O);
        /* ARC params take ownership: retain borrowed, transfer owned */
        if (callee_owns && needs_release(ptypes[i]))
            gen_expr_owned(e->args[i], ptypes[i]);
        else gen_expr_as(e->args[i], ptypes[i]);
    }
}

static void gen_expr(Expr *e) {
    switch (e->kind) {
    case EX_INT: fprintf(O, "INT64_C(%lld)", (long long)e->ival); break;
    case EX_DOUBLE: fprintf(O, "%.17g", e->dval); break;
    case EX_BOOL: fputs(e->bval ? "true" : "false", O); break;
    case EX_STRING:
        fputs("tbn_pool_adopt_s(tbn_str_new(", O);
        gen_string_literal(e->str);
        fputs("))", O);
        break;
    case EX_VAR: { char *m = mangle_name(e->str); fputs(m, O); tibyan_xfree(m); break; }
    case EX_NULL:
        fputs("tbn_val_null()", O);
        break;
    case EX_MAP: {
        int id = tmp_counter++;
        fprintf(O, "tbn_pool_adopt_m(({ TbnMap *__m%d = tbn_map_new();", id);
        for (size_t i = 0; i < e->nargs; i += 2) {
            fprintf(O, " tbn_map_set(__m%d, ", id);
            gen_expr_as(e->args[i], TY_STRING);
            fputs(", ", O);
            gen_expr_as(e->args[i+1], TY_ANY);
            fputs(");", O);
        }
        fprintf(O, " __m%d; }))", id);
        break;
    }
    case EX_FIELD: {
        if (e->left->type == TY_ANY) {
            fputs("tbn_pool_adopt_v(({ TbnString *__k = tbn_str_new(", O);
            gen_string_literal(e->str);
            fputs("); TbnValue __v = tbn_map_get(tbn_unbox_map(", O);
            gen_expr(e->left);
            fputs("), __k); tbn_str_release(__k); __v; }))", O);
            break;
        }
        char *fm = mangle_name(e->str);
        fputc('(', O); gen_expr(e->left);
        fprintf(O, ").%s", fm);
        tibyan_xfree(fm);
        break;
    }
    case EX_TERNARY:
        fputs("((", O); gen_expr_as(e->left, TY_BOOL); fputs(") ? ", O);
        if (e->type == TY_ANY) {
            gen_expr_as(e->args[0], TY_ANY);
            fputs(" : ", O);
            gen_expr_as(e->args[1], TY_ANY);
        } else if (e->type == TY_DOUBLE) {
            gen_expr_as(e->args[0], TY_DOUBLE);
            fputs(" : ", O);
            gen_expr_as(e->args[1], TY_DOUBLE);
        } else {
            gen_expr(e->args[0]);
            fputs(" : ", O);
            gen_expr(e->args[1]);
        }
        fputc(')', O);
        break;
    case EX_SLICE:
        fputs("tbn_pool_adopt_l(tbn_list_slice(", O);
        if (e->left->type == TY_ANY) {
            fputs("tbn_unbox_list(", O); gen_expr(e->left); fputc(')', O);
        } else gen_expr(e->left);
        fputs(", ", O);
        if (e->args[0]) gen_expr_as(e->args[0], TY_INT); else fputs("0", O);
        fputs(", ", O);
        if (e->args[1]) gen_expr_as(e->args[1], TY_INT);
        else fputs("INT64_MAX", O);
        fputs("))", O);
        break;
    case EX_LIST:
        fprintf(O, "tbn_pool_adopt_l(tbn_list_of(INT64_C(%zu)", e->nargs);
        for (size_t i = 0; i < e->nargs; i++) {
            fputs(", ", O);
            gen_expr_as(e->args[i], TY_ANY);
        }
        fputs("))", O);
        break;
    case EX_INDEX:
        if (e->left->type == TY_MAP) {
            fputs("tbn_pool_adopt_v(tbn_map_get(", O);
            gen_expr(e->left); fputs(", ", O); gen_expr_as(e->right, TY_STRING);
            fputs("))", O);
        } else if (e->left->type == TY_ANY && e->right->type == TY_STRING) {
            fputs("tbn_pool_adopt_v(tbn_map_get(tbn_unbox_map(", O);
            gen_expr(e->left); fputs("), ", O); gen_expr(e->right);
            fputs("))", O);
        } else if (e->left->type == TY_STRING) {
            fputs("tbn_pool_adopt_s(tbn_str_char_at(", O);
            gen_expr(e->left); fputs(", ", O); gen_expr_as(e->right, TY_INT);
            fputs("))", O);
        } else if (e->left->type == TY_ANY) {
            fputs("tbn_pool_adopt_v(tbn_list_get(tbn_unbox_list(", O);
            gen_expr(e->left); fputs("), ", O); gen_expr_as(e->right, TY_INT);
            fputs("))", O);
        } else {
            fputs("tbn_pool_adopt_v(tbn_list_get(", O);
            gen_expr(e->left); fputs(", ", O); gen_expr_as(e->right, TY_INT);
            fputs("))", O);
        }
        break;
    case EX_CALL: {
        StructDecl *sd = find_struct_cg(e->str);
        if (sd) {
            char *sm = mangle_name(sd->name);
            fprintf(O, "((struct %s){", sm);
            tibyan_xfree(sm);
            for (size_t i = 0; i < e->nargs; i++) {
                if (i) fputs(", ", O);
                char *fm = mangle_name(sd->fields[i].name);
                fprintf(O, ".%s = ", fm);
                tibyan_xfree(fm);
                gen_expr_owned_named(e->args[i], sd->fields[i].type,
                                     sd->fields[i].type_name);
            }
            fputs("})", O);
            break;
        }
        Func *f = find_func(G, e->str);
        const Builtin *bi = f ? NULL : tibyan_find_builtin(G, e->str);
        Type ptypes[64];
        size_t np = f ? f->nparams : (size_t)bi->nparams;
        for (size_t i = 0; i < np && i < 64; i++)
            ptypes[i] = f ? f->params[i].type : bi->params[i];
        if (is_arc(e->type)) {
            const char *adopt = e->type == TY_STRING ? "tbn_pool_adopt_s" :
                                e->type == TY_LIST ? "tbn_pool_adopt_l" :
                                e->type == TY_MAP ? "tbn_pool_adopt_m" : "tbn_pool_adopt_v";
            fprintf(O, "%s(", adopt);
        }
        if (bi) {
            fprintf(O, "%s(", bi->csym);
            gen_call_args(e, ptypes, false);
            fputc(')', O);
        } else {
            char *m = mangle_name(e->str);
            fprintf(O, "%s(", m); tibyan_xfree(m);
            gen_call_args(e, ptypes, true);
            fputc(')', O);
        }
        if (is_arc(e->type)) fputc(')', O);
        break;
    }
    case EX_UNARY:
        if (strcmp(e->str, "!") == 0) {
            fputs("(!(", O); gen_expr_as(e->left, TY_BOOL); fputs("))", O);
        } else if (strcmp(e->str, "-") == 0) {
            if (e->type == TY_ANY) {
                fputs("tbn_pool_adopt_v(tbn_val_neg(", O);
                gen_expr(e->left); fputs("))", O);
            } else if (e->type == TY_INT) {
                fputs("tbn_neg_i(", O); gen_expr(e->left); fputc(')', O);
            } else { fputs("(-(", O); gen_expr(e->left); fputs("))", O); }
        } else if (strcmp(e->str, "~") == 0) {
            fputs("(~(", O); gen_expr_as(e->left, TY_INT); fputs("))", O);
        } else gen_expr(e->left);
        break;
    case EX_BINARY: {
        const char *op = e->str;
        bool any = e->left->type == TY_ANY || e->right->type == TY_ANY;
        bool cmp = strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 ||
                   strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
                   strcmp(op, ">") == 0 || strcmp(op, ">=") == 0;
        if (any && cmp) {
            fprintf(O, "tbn_val_compare(");
            gen_expr_as(e->left, TY_ANY);
            fprintf(O, ", ");
            gen_expr_as(e->right, TY_ANY);
            fprintf(O, ", \"%s\")", op);
        } else if (any && strcmp(op, "&&") != 0 && strcmp(op, "||") != 0) {
            fprintf(O, "tbn_pool_adopt_v(tbn_val_binary(");
            gen_expr_as(e->left, TY_ANY);
            fprintf(O, ", ");
            gen_expr_as(e->right, TY_ANY);
            fprintf(O, ", \"%s\"))", op);
        } else if (e->type == TY_STRING) { /* concat */
            fputs("tbn_pool_adopt_s(tbn_str_concat(", O);
            gen_expr(e->left); fputs(", ", O); gen_expr(e->right);
            fputs("))", O);
        } else if (e->left->type == TY_STRING && cmp) {
            fprintf(O, "(strcmp(");
            gen_expr(e->left); fputs("->data, ", O); gen_expr(e->right);
            fprintf(O, "->data) %s 0)", op);
        } else if ((e->left->type == TY_LIST || e->left->type == TY_MAP) && cmp) {
            fputs("tbn_val_compare(", O);
            gen_expr_as(e->left, TY_ANY);
            fputs(", ", O);
            gen_expr_as(e->right, TY_ANY);
            fprintf(O, ", \"%s\")", op);
        } else if (strcmp(op, "%") == 0) {
            fputs("(({ int64_t __a = ", O); gen_expr(e->left);
            fputs("; int64_t __b = ", O); gen_expr(e->right);
            fputs("; if (__b == 0) tbn_runtime_error(\"باقي القسمة على صفر\", \"تأكد أن المقسوم عليه في % لا يساوي صفرًا\"); (__a == INT64_MIN && __b == -1) ? 0 : __a % __b; }))", O);
        } else if (strcmp(op, "<<") == 0 || strcmp(op, ">>") == 0) {
            fputs(strcmp(op, "<<") == 0 ? "tbn_shl_i(" : "tbn_shr_i(", O);
            gen_expr(e->left); fputs(", ", O); gen_expr(e->right); fputc(')', O);
        } else if (strcmp(op, "&") == 0 || strcmp(op, "|") == 0) {
            fputc('(', O); gen_expr(e->left);
            fprintf(O, " %s ", op); gen_expr(e->right);
            fputc(')', O);
        } else if (strcmp(op, "^") == 0) {
            if (e->type == TY_INT) {
                fputs("tbn_pow_i(", O); gen_expr(e->left); fputs(", ", O);
                gen_expr(e->right); fputc(')', O);
            } else {
                fputs("tbn_pow_d(", O); gen_expr_as(e->left, TY_DOUBLE);
                fputs(", ", O); gen_expr_as(e->right, TY_DOUBLE); fputc(')', O);
            }
        } else if (strcmp(op, "/") == 0) {
            bool dbl = e->left->type == TY_DOUBLE || e->right->type == TY_DOUBLE;
            if (dbl) {
                fputs("tbn_div_d(", O); gen_expr_as(e->left, TY_DOUBLE);
                fputs(", ", O); gen_expr_as(e->right, TY_DOUBLE); fputc(')', O);
            } else {
                fputs("tbn_div_i(", O); gen_expr(e->left); fputs(", ", O);
                gen_expr(e->right); fputc(')', O);
            }
        } else if (strcmp(op, "+") == 0 || strcmp(op, "-") == 0 || strcmp(op, "*") == 0) {
            bool dbl = e->left->type == TY_DOUBLE || e->right->type == TY_DOUBLE;
            if (dbl) {
                fputs("tbn_check_d((", O);
                gen_expr_as(e->left, TY_DOUBLE);
                fprintf(O, " %s ", op);
                gen_expr_as(e->right, TY_DOUBLE);
                fputs("))", O);
            } else {
                const char *fn = strcmp(op, "+") == 0 ? "tbn_add_i" :
                                 strcmp(op, "-") == 0 ? "tbn_sub_i" : "tbn_mul_i";
                fprintf(O, "%s(", fn); gen_expr(e->left); fputs(", ", O);
                gen_expr(e->right); fputc(')', O);
            }
        } else {
            bool dbl = (e->left->type == TY_DOUBLE || e->right->type == TY_DOUBLE) &&
                       e->left->type != TY_BOOL && e->right->type != TY_BOOL;
            fputc('(', O);
            if (dbl) gen_expr_as(e->left, TY_DOUBLE); else gen_expr(e->left);
            fprintf(O, " %s ", op);
            if (dbl) gen_expr_as(e->right, TY_DOUBLE); else gen_expr(e->right);
            fputc(')', O);
        }
        break;
    }
    }
}

static void gen_stmts(Stmt *s, Type ret);
static void gen_block(Stmt *body, Type ret) {
    int mark = pool_mark_id++;
    ind(); fputs("{\n", O);
    indent_level++;
    ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
    scope_push();
    gen_stmts(body, ret);
    scope_pop_release();
    ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
    indent_level--;
    ind(); fputs("}\n", O);
}
/* after each statement, drain temporaries created by it (mark of enclosing block) */
static int current_mark_stack[64];
static int current_mark_sp = 0;

static void gen_stmt(Stmt *s, Type ret) {
    switch (s->kind) {
    case ST_VAR: {
        char *m = mangle_name(s->name);
        char *ct = c_type_named(s->decl_type, s->decl_type_name);
        ind(); fprintf(O, "%s %s", ct, m);
        tibyan_xfree(ct);
        if (s->expr) {
            fputs(" = ", O);
            gen_expr_owned_named(s->expr, s->decl_type, s->decl_type_name);
        } else if (s->decl_type == TY_INT) fputs(" = 0", O);
        else if (s->decl_type == TY_DOUBLE) fputs(" = 0.0", O);
        else if (s->decl_type == TY_BOOL) fputs(" = false", O);
        else if (s->decl_type == TY_STRING) fputs(" = tbn_str_new(\"\")", O);
        else if (s->decl_type == TY_LIST) fputs(" = tbn_list_new()", O);
        else if (s->decl_type == TY_MAP) fputs(" = tbn_map_new()", O);
        else if (s->decl_type == TY_ANY) fputs(" = tbn_val_int(0)", O);
        else if (s->decl_type == TY_STRUCT) {
            char *sm = mangle_name(s->decl_type_name);
            fprintf(O, " = tbn_default_%s()", sm);
            tibyan_xfree(sm);
        }
        fputs(";\n", O);
        ind(); fprintf(O, "(void)%s;\n", m); /* متغير غير مستخدم ليس خطأ C */
        tibyan_xfree(m);
        scope_add_named(s->name, s->decl_type, s->decl_type_name);
        break;
    }
    case ST_ASSIGN: {
        char *m = mangle_name(s->name);
        if (needs_release(s->decl_type)) {
            int id = tmp_counter++;
            char *ct = c_type_named(s->decl_type, s->decl_type_name);
            ind(); fprintf(O, "%s __tmp%d = ", ct, id);
            tibyan_xfree(ct);
            gen_expr_owned_named(s->expr, s->decl_type, s->decl_type_name);
            fputs(";\n", O);
            ind();
            if (s->decl_type == TY_STRING) fprintf(O, "tbn_str_release(%s);\n", m);
            else if (s->decl_type == TY_LIST) fprintf(O, "tbn_list_release(%s);\n", m);
            else if (s->decl_type == TY_MAP) fprintf(O, "tbn_map_release(%s);\n", m);
            else if (s->decl_type == TY_STRUCT) {
                char *sm = mangle_name(s->decl_type_name);
                fprintf(O, "tbn_release_%s(%s);\n", sm, m);
                tibyan_xfree(sm);
            } else fprintf(O, "tbn_value_release(%s);\n", m);
            ind(); fprintf(O, "%s = __tmp%d;\n", m, id);
        } else {
            ind(); fprintf(O, "%s = ", m);
            gen_expr_as(s->expr, s->decl_type);
            fputs(";\n", O);
        }
        tibyan_xfree(m);
        break;
    }
    case ST_INDEX_ASSIGN:
        if (s->args[0]->type == TY_MAP ||
            (s->args[0]->type == TY_ANY && s->args[1]->type == TY_STRING)) {
            ind(); fputs("tbn_map_set(", O);
            if (s->args[0]->type == TY_ANY) {
                fputs("tbn_unbox_map(", O); gen_expr(s->args[0]); fputc(')', O);
            } else gen_expr(s->args[0]);
            fputs(", ", O); gen_expr_as(s->args[1], TY_STRING);
            fputs(", ", O); gen_expr_as(s->expr, TY_ANY);
            fputs(");\n", O);
            break;
        }
        ind(); fputs("tbn_list_set(", O);
        if (s->args[0]->type == TY_ANY) {
            fputs("tbn_unbox_list(", O); gen_expr(s->args[0]); fputc(')', O);
        } else gen_expr(s->args[0]);
        fputs(", ", O); gen_expr_as(s->args[1], TY_INT);
        fputs(", ", O); gen_expr_as(s->expr, TY_ANY);
        fputs(");\n", O);
        break;
    case ST_FIELD_ASSIGN: {
        if (s->args[0]->type == TY_ANY) {
            ind(); fputs("{ TbnString *__k = tbn_str_new(", O);
            gen_string_literal(s->name);
            fputs("); tbn_map_set(tbn_unbox_map(", O);
            gen_expr(s->args[0]);
            fputs("), __k, ", O);
            gen_expr_as(s->expr, TY_ANY);
            fputs("); tbn_str_release(__k); }\n", O);
            break;
        }
        char *fm = mangle_name(s->name);
        if (needs_release(s->decl_type)) {
            int id = tmp_counter++;
            char *ct = c_type_named(s->decl_type, s->decl_type_name);
            ind(); fprintf(O, "%s __tmp%d = ", ct, id);
            tibyan_xfree(ct);
            gen_expr_owned_named(s->expr, s->decl_type, s->decl_type_name);
            fputs(";\n", O);
            ind();
            if (s->decl_type == TY_STRING) fputs("tbn_str_release((", O);
            else if (s->decl_type == TY_LIST) fputs("tbn_list_release((", O);
            else if (s->decl_type == TY_MAP) fputs("tbn_map_release((", O);
            else if (s->decl_type == TY_STRUCT) {
                char *sm = mangle_name(s->decl_type_name);
                fprintf(O, "tbn_release_%s((", sm);
                tibyan_xfree(sm);
            } else fputs("tbn_value_release((", O);
            gen_expr(s->args[0]);
            fprintf(O, ").%s);\n", fm);
            ind(); fputc('(', O); gen_expr(s->args[0]);
            fprintf(O, ").%s = __tmp%d;\n", fm, id);
        } else {
            ind(); fputc('(', O); gen_expr(s->args[0]);
            fprintf(O, ").%s = ", fm);
            gen_expr_as(s->expr, s->decl_type);
            fputs(";\n", O);
        }
        tibyan_xfree(fm);
        break;
    }
    case ST_PRINT:
    case ST_WRITE:
        for (size_t i = 0; i < s->nargs; i++) {
            Expr *a = s->args[i];
            ind();
            if (i) { fputs("fputs(\" \", stdout);\n", O); ind(); }
            switch (a->type) {
            case TY_INT:
                fputs("tbn_print_int(", O); gen_expr(a); fputs(");\n", O); break;
            case TY_DOUBLE:
                fputs("tbn_print_double(", O); gen_expr(a); fputs(");\n", O); break;
            case TY_BOOL:
                fputs("fputs((", O); gen_expr(a);
                fputs(") ? \"صح\" : \"خطأ\", stdout);\n", O);
                break;
            case TY_STRING: {
                int id = tmp_counter++;
                fprintf(O, "{ TbnString *__ps%d = ", id); gen_expr(a);
                fprintf(O, "; if (!__ps%d) tbn_null_error(); fputs(__ps%d->data, stdout); }\n", id, id);
                break;
            }
            case TY_LIST:
                fputs("tbn_print_value(tbn_val_list(", O); gen_expr(a); fputs("));\n", O); break;
            case TY_MAP:
                fputs("tbn_print_value(tbn_val_map(", O); gen_expr(a); fputs("));\n", O); break;
            case TY_STRUCT: {
                StructDecl *sd = find_struct_cg(a->type_name);
                int id = tmp_counter++;
                char *ct = c_type_named(TY_STRUCT, a->type_name);
                fprintf(O, "{ %s __sv%d = ", ct, id);
                tibyan_xfree(ct);
                gen_expr(a);
                fputs("; ", O);
                fprintf(O, "fputs(\"%s{\", stdout); ", sd ? sd->name : "");
                if (sd) for (size_t fi = 0; fi < sd->nfields; fi++) {
                    char *fm = mangle_name(sd->fields[fi].name);
                    if (fi) fputs("fputs(\", \", stdout); ", O);
                    fprintf(O, "fputs(\"%s: \", stdout); ", sd->fields[fi].name);
                    switch (sd->fields[fi].type) {
                    case TY_INT:
                        fprintf(O, "tbn_print_int(__sv%d.%s); ", id, fm); break;
                    case TY_DOUBLE:
                        fprintf(O, "tbn_print_double(__sv%d.%s); ", id, fm); break;
                    case TY_BOOL:
                        fprintf(O, "fputs(__sv%d.%s ? \"صح\" : \"خطأ\", stdout); ", id, fm); break;
                    case TY_STRING:
                        fprintf(O, "fputs(__sv%d.%s->data, stdout); ", id, fm); break;
                    case TY_LIST:
                        fprintf(O, "tbn_print_value(tbn_val_list(__sv%d.%s)); ", id, fm); break;
                    case TY_MAP:
                        fprintf(O, "tbn_print_value(tbn_val_map(__sv%d.%s)); ", id, fm); break;
                    default:
                        fprintf(O, "tbn_print_value(__sv%d.%s); ", id, fm); break;
                    }
                    tibyan_xfree(fm);
                }
                fputs("fputc('}', stdout); }\n", O);
                break;
            }
            case TY_ANY:
                fputs("tbn_print_value(", O); gen_expr(a); fputs(");\n", O); break;
            default: break;
            }
        }
        if (s->kind == ST_PRINT) { ind(); fputs("fputc('\\n', stdout);\n", O); }
        else { ind(); fputs("fflush(stdout);\n", O); }
        break;
    case ST_IF: {
        int mark = pool_mark_id++;
        ind(); fprintf(O, "{ size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        indent_level++;
        ind(); fputs("bool __cond = ", O); gen_expr_as(s->expr, TY_BOOL); fputs(";\n", O);
        ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
        ind(); fputs("if (__cond)\n", O);
        gen_block(s->then_body, ret);
        if (s->else_body) {
            ind(); fputs("else\n", O);
            if (s->else_body->kind == ST_IF && !s->else_body->next)
                gen_stmt(s->else_body, ret);
            else
                gen_block(s->else_body, ret);
        }
        indent_level--;
        ind(); fputs("}\n", O);
        break;
    }
    case ST_WHILE: {
        int mark = pool_mark_id++;
        ind(); fprintf(O, "{ size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        indent_level++;
        ind(); fputs("while (1) {\n", O);
        indent_level++;
        ind(); fputs("bool __cond = ", O); gen_expr_as(s->expr, TY_BOOL); fputs(";\n", O);
        ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
        ind(); fputs("if (!__cond) break;\n", O);
        /* body as block contents */
        {
            int bmark = pool_mark_id++;
            ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", bmark, bmark);
            scope_push();
            loop_stack[loop_sp++] = (LoopCtx){scope_count(), bmark, try_depth, false, -1};
            gen_stmts(s->then_body, ret);
            loop_sp--;
            scope_pop_release();
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", bmark);
        }
        indent_level--;
        ind(); fputs("}\n", O);
        indent_level--;
        ind(); fputs("}\n", O);
        break;
    }
    case ST_DOWHILE: {
        int mark = pool_mark_id++;
        ind(); fprintf(O, "{ size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        indent_level++;
        ind(); fputs("while (1) {\n", O);
        indent_level++;
        {
            int bmark = pool_mark_id++;
            ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", bmark, bmark);
            scope_push();
            loop_stack[loop_sp++] = (LoopCtx){scope_count(), bmark, try_depth, false, -1};
            gen_stmts(s->then_body, ret);
            loop_sp--;
            scope_pop_release();
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", bmark);
        }
        ind(); fputs("bool __cond = ", O); gen_expr_as(s->expr, TY_BOOL); fputs(";\n", O);
        ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
        ind(); fputs("if (!__cond) break;\n", O);
        indent_level--;
        ind(); fputs("}\n", O);
        indent_level--;
        ind(); fputs("}\n", O);
        break;
    }
    case ST_BREAK:
    case ST_CONTINUE: {
        LoopCtx *ctx = NULL;
        for (int i = loop_sp - 1; i >= 0; i--) {
            if (s->kind == ST_BREAK || !loop_stack[i].is_switch) {
                ctx = &loop_stack[i];
                break;
            }
        }
        if (ctx) {
            release_above(ctx->scope_target);
            gen_try_pops(ctx->try_depth);
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", ctx->mark);
        }
        if (s->kind == ST_BREAK && ctx && ctx->label_id >= 0) {
            ind(); fprintf(O, "goto __sw_end%d;\n", ctx->label_id);
        } else {
            ind(); fputs(s->kind == ST_BREAK ? "break;\n" : "continue;\n", O);
        }
        break;
    }
    case ST_SWITCH: {
        int id = tmp_counter++;
        int mark = pool_mark_id++;
        ind(); fputs("{\n", O);
        indent_level++;
        ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        if (s->decl_type == TY_STRING) {
            ind(); fprintf(O, "TbnString *__sw%d = tbn_str_retain(", id);
            gen_expr(s->expr); fputs(");\n", O);
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
            ind(); fprintf(O, "bool __done%d = false;\n", id);
            Stmt *def = NULL;
            for (Stmt *cs = s->then_body; cs; cs = cs->next) {
                if (!cs->expr) { def = cs; continue; }
                gen_set_loc(cs->file, cs->line);
                ind(); fprintf(O, "if (!__done%d && strcmp(__sw%d->data, (", id, id);
                gen_expr(cs->expr);
                fputs(")->data) == 0) {\n", O);
                indent_level++;
                ind(); fprintf(O, "__done%d = true;\n", id);
                loop_stack[loop_sp++] = (LoopCtx){scope_count(), mark, try_depth, true, id};
                gen_block(cs->then_body, ret);
                loop_sp--;
                indent_level--;
                ind(); fputs("}\n", O);
            }
            if (def) {
                ind(); fprintf(O, "if (!__done%d) {\n", id);
                indent_level++;
                loop_stack[loop_sp++] = (LoopCtx){scope_count(), mark, try_depth, true, id};
                gen_block(def->then_body, ret);
                loop_sp--;
                indent_level--;
                ind(); fputs("}\n", O);
            }
            ind(); fprintf(O, "if (0) goto __sw_end%d;\n", id);
            ind(); fprintf(O, "__sw_end%d: ;\n", id);
            ind(); fprintf(O, "tbn_str_release(__sw%d);\n", id);
        } else {
            ind(); fprintf(O, "int64_t __sw%d = ", id);
            gen_expr_as(s->expr, TY_INT);
            fputs(";\n", O);
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
            ind(); fprintf(O, "switch (__sw%d) {\n", id);
            for (Stmt *cs = s->then_body; cs; cs = cs->next) {
                if (cs->expr) {
                    ind(); fputs("case ", O);
                    gen_expr_as(cs->expr, TY_INT);
                    fputs(": {\n", O);
                } else {
                    ind(); fputs("default: {\n", O);
                }
                indent_level++;
                loop_stack[loop_sp++] = (LoopCtx){scope_count(), mark, try_depth, true, -1};
                gen_block(cs->then_body, ret);
                loop_sp--;
                ind(); fputs("break;\n", O);
                indent_level--;
                ind(); fputs("}\n", O);
            }
            ind(); fputs("}\n", O);
        }
        indent_level--;
        ind(); fputs("}\n", O);
        break;
    }
    case ST_TRY: {
        int id = tmp_counter++;
        char *em = mangle_name(s->name);
        ind(); fputs("{\n", O);
        indent_level++;
        ind(); fprintf(O, "jmp_buf __jb%d;\n", id);
        ind(); fprintf(O, "tbn_try_push(&__jb%d);\n", id);
        ind(); fprintf(O, "if (setjmp(__jb%d) == 0) {\n", id);
        indent_level++;
        try_depth++;
        gen_block(s->then_body, ret);
        try_depth--;
        ind(); fputs("tbn_try_pop();\n", O);
        indent_level--;
        ind(); fputs("} else {\n", O);
        indent_level++;
        ind(); fprintf(O, "TbnString *%s = tbn_str_new(tbn_error_msg);\n", em);
        scope_push();
        scope_add(s->name, TY_STRING);
        {
            int bmark = pool_mark_id++;
            ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", bmark, bmark);
            gen_stmts(s->else_body, ret);
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", bmark);
        }
        scope_pop_release();
        indent_level--;
        ind(); fputs("}\n", O);
        indent_level--;
        ind(); fputs("}\n", O);
        tibyan_xfree(em);
        break;
    }
    case ST_CASE:
        break;
    case ST_FOREACH: {
        char *m = mangle_name(s->name);
        int id = tmp_counter++;
        if (s->nargs > 0) { /* range */
            int rid = tmp_counter++;
            ind(); fputs("{\n", O);
            indent_level++;
            ind(); fprintf(O, "int64_t __end%d = ", rid);
            gen_expr_as(s->args[0], TY_INT); fputs(";\n", O);
            ind(); fprintf(O, "int64_t __step%d = ", rid);
            if (s->nargs > 1) gen_expr_as(s->args[1], TY_INT);
            else fputs("1", O);
            fputs(";\n", O);
            ind(); fprintf(O, "if (__step%d == 0) __step%d = 1;\n", rid, rid);
            ind(); fprintf(O, "for (int64_t %s = ", m);
            gen_expr_as(s->expr, TY_INT);
            fprintf(O, "; __step%d > 0 ? %s <= __end%d : %s >= __end%d; %s += __step%d) {\n",
                    rid, m, rid, m, rid, m, rid);
            indent_level++;
            {
                int bmark = pool_mark_id++;
                ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", bmark, bmark);
                scope_push();
                loop_stack[loop_sp++] = (LoopCtx){scope_count(), bmark, try_depth, false, -1};
                gen_stmts(s->then_body, ret);
                loop_sp--;
                scope_pop_release();
                ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", bmark);
            }
            indent_level--;
            ind(); fputs("}\n", O);
            indent_level--;
            ind(); fputs("}\n", O);
        } else {
            ind(); fprintf(O, "{\n");
            indent_level++;
            ind(); fprintf(O, "TbnList *__seq%d = ", id);
            if (s->expr->type == TY_MAP) {
                fputs("tbn_map_keys(", O); gen_expr(s->expr); fputs(");\n", O);
            } else if (s->expr->type == TY_ANY) {
                fputs("tbn_unbox_list(", O); gen_expr(s->expr); fputs(");\n", O);
            } else { gen_expr(s->expr); fputs(";\n", O); }
            ind(); fprintf(O, "tbn_list_retain(__seq%d);\n", id);
            ind(); fprintf(O, "for (size_t __i%d = 0; __i%d < __seq%d->len; __i%d++) {\n",
                           id, id, id, id);
            indent_level++;
            ind(); fprintf(O, "TbnValue %s = __seq%d->items[__i%d]; (void)%s;\n", m, id, id, m);
            ind(); fprintf(O, "tbn_value_retain(%s);\n", m);
            scope_push();
            scope_add(s->name, TY_ANY);
            {
                int bmark = pool_mark_id++;
                ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", bmark, bmark);
                loop_stack[loop_sp++] = (LoopCtx){scope_count(), bmark, try_depth, false, -1};
                gen_stmts(s->then_body, ret);
                loop_sp--;
                ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", bmark);
            }
            scope_pop_release();
            indent_level--;
            ind(); fputs("}\n", O);
            ind(); fprintf(O, "tbn_list_release(__seq%d);\n", id);
            indent_level--;
            ind(); fputs("}\n", O);
        }
        tibyan_xfree(m);
        break;
    }
    case ST_RETURN:
        if (ret == TY_VOID) {
            release_all_scopes();
            gen_try_pops(0);
            ind(); fputs("tbn_pool_drain_to(__pool_mark_func);\n", O);
            ind(); fputs("tbn_loc = __prev_loc;\n", O);
            ind(); fputs("tbn_call_leave();\n", O);
            ind(); fputs("return;\n", O);
        } else {
            int id = tmp_counter++;
            char *ct = c_type_named(ret, cur_ret_type_name);
            ind(); fprintf(O, "%s __ret%d = ", ct, id);
            tibyan_xfree(ct);
            gen_expr_owned_named(s->expr, ret, cur_ret_type_name);
            fputs(";\n", O);
            release_all_scopes();
            gen_try_pops(0);
            ind(); fputs("tbn_pool_drain_to(__pool_mark_func);\n", O);
            ind(); fputs("tbn_loc = __prev_loc;\n", O);
            ind(); fputs("tbn_call_leave();\n", O);
            ind(); fprintf(O, "return __ret%d;\n", id);
        }
        break;
    case ST_EXPR:
        ind();
        if (s->expr->type == TY_VOID) { gen_expr(s->expr); fputs(";\n", O); }
        else { fputs("(void)(", O); gen_expr(s->expr); fputs(");\n", O); }
        break;
    case ST_BLOCK:
        gen_block(s->then_body, ret);
        break;
    }
    (void)expr_owned;
}

static bool expr_may_temp(Expr *e) {
    if (!e) return false;
    if (is_arc(e->type) && e->kind != EX_VAR) return true;
    if (e->kind == EX_CALL) return true;
    if (expr_may_temp(e->left) || expr_may_temp(e->right)) return true;
    for (size_t i = 0; i < e->nargs; i++)
        if (expr_may_temp(e->args[i])) return true;
    return false;
}
static bool stmt_may_temp(Stmt *s) {
    if (expr_may_temp(s->expr)) return true;
    for (size_t i = 0; i < s->nargs; i++)
        if (expr_may_temp(s->args[i])) return true;
    return false;
}
static void gen_stmts(Stmt *s, Type ret) {
    for (; s; s = s->next) {
        if (s->kind != ST_CASE) gen_set_loc(s->file, s->line);
        gen_stmt(s, ret);
        if (current_mark_sp > 0 && s->kind != ST_RETURN &&
            s->kind != ST_BREAK && s->kind != ST_CONTINUE &&
            stmt_may_temp(s)) {
            ind();
            fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n",
                    current_mark_stack[current_mark_sp - 1]);
        }
    }
}

#include "runtime_text.h"

static void gen_func_signature(Func *f, bool proto) {
    char *m = mangle_name(f->name);
    if (f->extern_symbol) {
        /* FFI: declare the C symbol; wrapper generated separately */
        fprintf(O, "extern %s %s(",
                f->ret == TY_STRING ? "const char *" : c_type(f->ret),
                f->extern_symbol);
        if (f->nparams == 0) fputs("void", O);
        for (size_t i = 0; i < f->nparams; i++) {
            if (i) fputs(", ", O);
            fprintf(O, "%s", f->params[i].type == TY_STRING ? "const char *"
                                                            : c_type(f->params[i].type));
        }
        fputs(");\n", O);
        if (!proto) {
            fprintf(O, "static %s %s(", c_type(f->ret), m);
            if (f->nparams == 0) fputs("void", O);
            for (size_t i = 0; i < f->nparams; i++) {
                if (i) fputs(", ", O);
                char *pm = mangle_name(f->params[i].name);
                fprintf(O, "%s %s", c_type(f->params[i].type), pm);
                tibyan_xfree(pm);
            }
            fputs(") {\n", O);
            indent_level = 1;
            if (f->ret != TY_VOID) {
                ind(); fprintf(O, "%s __res = ", c_type(f->ret));
            } else ind();
            if (f->ret == TY_STRING) fputs("tbn_str_new(", O);
            fprintf(O, "%s(", f->extern_symbol);
            for (size_t i = 0; i < f->nparams; i++) {
                if (i) fputs(", ", O);
                char *pm = mangle_name(f->params[i].name);
                if (f->params[i].type == TY_STRING) fprintf(O, "%s->data", pm);
                else fputs(pm, O);
                tibyan_xfree(pm);
            }
            fputc(')', O);
            if (f->ret == TY_STRING) fputc(')', O);
            fputs(";\n", O);
            /* ARC params were transferred to us: release them */
            for (size_t i = 0; i < f->nparams; i++) {
                if (!is_arc(f->params[i].type)) continue;
                char *pm = mangle_name(f->params[i].name);
                ind();
                if (f->params[i].type == TY_STRING) fprintf(O, "tbn_str_release(%s);\n", pm);
                else if (f->params[i].type == TY_LIST) fprintf(O, "tbn_list_release(%s);\n", pm);
                else fprintf(O, "tbn_value_release(%s);\n", pm);
                tibyan_xfree(pm);
            }
            if (f->ret != TY_VOID) { ind(); fputs("return __res;\n", O); }
            indent_level = 0;
            fputs("}\n\n", O);
        } else {
            fprintf(O, "static %s %s(", c_type(f->ret), m);
            if (f->nparams == 0) fputs("void", O);
            for (size_t i = 0; i < f->nparams; i++) {
                if (i) fputs(", ", O);
                fprintf(O, "%s", c_type(f->params[i].type));
            }
            fputs(");\n", O);
        }
        tibyan_xfree(m);
        return;
    }
    {
        char *ct = c_type_named(f->ret, f->ret_type_name);
        fprintf(O, "static TBN_UNUSED %s %s(", ct, m);
        tibyan_xfree(ct);
    }
    tibyan_xfree(m);
    if (f->nparams == 0) fputs("void", O);
    for (size_t i = 0; i < f->nparams; i++) {
        if (i) fputs(", ", O);
        char *pm = mangle_name(f->params[i].name);
        char *ct = c_type_named(f->params[i].type, f->params[i].type_name);
        fprintf(O, "%s %s", ct, pm);
        tibyan_xfree(ct);
        tibyan_xfree(pm);
    }
    fputs(proto ? ");\n" : ") {\n", O);
}

void codegen_program(Program *prog, FILE *out) {
    G = prog; tibyan_cg_prog = prog;
    O = out; indent_level = 0; tmp_counter = 0;
    scope_vars = NULL; scope_sp = 0; current_mark_sp = 0; pool_mark_id = 0;
    loop_sp = 0; try_depth = 0; cur_ret_type_name = NULL;
    fputs(RUNTIME, out);
    fputc('\n', out);
    /* بنى */
    for (StructDecl *sd = prog->structs; sd; sd = sd->next) {
        char *sm = mangle_name(sd->name);
        fprintf(O, "struct %s {\n", sm);
        for (size_t i = 0; i < sd->nfields; i++) {
            char *fm = mangle_name(sd->fields[i].name);
            char *ct = c_type_named(sd->fields[i].type, sd->fields[i].type_name);
            fprintf(O, "    %s %s;\n", ct, fm);
            tibyan_xfree(ct); tibyan_xfree(fm);
        }
        fputs("};\n", O);
        fprintf(O, "static TBN_UNUSED struct %s tbn_retain_%s(struct %s v) { (void)v;\n", sm, sm, sm);
        for (size_t i = 0; i < sd->nfields; i++) {
            if (!needs_release(sd->fields[i].type)) continue;
            char *fm = mangle_name(sd->fields[i].name);
            indent_level = 1; ind();
            if (sd->fields[i].type == TY_STRING) fprintf(O, "tbn_str_retain(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_LIST) fprintf(O, "tbn_list_retain(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_MAP) fprintf(O, "tbn_map_retain(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_STRUCT) {
                char *fm2 = mangle_name(sd->fields[i].type_name);
                fprintf(O, "tbn_retain_%s(v.%s);\n", fm2, fm);
                tibyan_xfree(fm2);
            } else fprintf(O, "tbn_value_retain(v.%s);\n", fm);
            tibyan_xfree(fm);
        }
        indent_level = 1; ind(); fputs("return v;\n", O);
        indent_level = 0;
        fputs("}\n", O);
        fprintf(O, "static TBN_UNUSED void tbn_release_%s(struct %s v) { (void)v;\n", sm, sm);
        for (size_t i = 0; i < sd->nfields; i++) {
            if (!needs_release(sd->fields[i].type)) continue;
            char *fm = mangle_name(sd->fields[i].name);
            indent_level = 1; ind();
            if (sd->fields[i].type == TY_STRING) fprintf(O, "tbn_str_release(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_LIST) fprintf(O, "tbn_list_release(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_MAP) fprintf(O, "tbn_map_release(v.%s);\n", fm);
            else if (sd->fields[i].type == TY_STRUCT) {
                char *fm2 = mangle_name(sd->fields[i].type_name);
                fprintf(O, "tbn_release_%s(v.%s);\n", fm2, fm);
                tibyan_xfree(fm2);
            } else fprintf(O, "tbn_value_release(v.%s);\n", fm);
            tibyan_xfree(fm);
        }
        indent_level = 0;
        fputs("}\n", O);
        fprintf(O, "static TBN_UNUSED struct %s tbn_default_%s(void) {\n", sm, sm);
        indent_level = 1; ind();
        fprintf(O, "struct %s v;\n", sm);
        for (size_t i = 0; i < sd->nfields; i++) {
            char *fm = mangle_name(sd->fields[i].name);
            ind();
            switch (sd->fields[i].type) {
            case TY_INT: fprintf(O, "v.%s = 0;\n", fm); break;
            case TY_DOUBLE: fprintf(O, "v.%s = 0.0;\n", fm); break;
            case TY_BOOL: fprintf(O, "v.%s = false;\n", fm); break;
            case TY_STRING: fprintf(O, "v.%s = tbn_str_new(\"\");\n", fm); break;
            case TY_LIST: fprintf(O, "v.%s = tbn_list_new();\n", fm); break;
            case TY_MAP: fprintf(O, "v.%s = tbn_map_new();\n", fm); break;
            case TY_STRUCT: {
                char *fm2 = mangle_name(sd->fields[i].type_name);
                fprintf(O, "v.%s = tbn_default_%s();\n", fm, fm2);
                tibyan_xfree(fm2);
                break;
            }
            default: fprintf(O, "v.%s = tbn_val_int(0);\n", fm); break;
            }
            tibyan_xfree(fm);
        }
        ind(); fputs("return v;\n", O);
        indent_level = 0;
        fputs("}\n\n", O);
        tibyan_xfree(sm);
    }
    /* تعدادات */
    for (EnumDecl *ed = prog->enums; ed; ed = ed->next) {
        for (size_t i = 0; i < ed->nvalues; i++) {
            char *vm = mangle_name(ed->values[i]);
            fprintf(O, "static TBN_UNUSED const int64_t %s = INT64_C(%zu);\n", vm, i);
            tibyan_xfree(vm);
        }
    }
    /* ثوابت عامة */
    for (Stmt *g = prog->globals; g; g = g->next) {
        char *gm = mangle_name(g->name);
        char *ct = c_type_named(g->decl_type, g->decl_type_name);
        fprintf(O, "static TBN_UNUSED %s %s;\n", ct, gm);
        tibyan_xfree(ct); tibyan_xfree(gm);
    }
    fputc('\n', out);
    for (Func *f = prog->funcs; f; f = f->next) gen_func_signature(f, true);
    fputc('\n', out);
    for (Func *f = prog->funcs; f; f = f->next) {
        if (f->extern_symbol) { gen_func_signature(f, false); continue; }
        gen_func_signature(f, false);
        indent_level = 1;
        cur_func_name = f->name;
        ind(); fputs("const TbnLoc *__prev_loc = tbn_loc;\n", O);
        /* فحص العمق قبل تغيير الموقع: الخطأ يسمّي موضع النداء والدالة المنادية */
        ind(); fputs("tbn_call_enter();\n", O);
        gen_set_loc(f->file, f->line);
        ind(); fputs("size_t __pool_mark_func = tbn_pool_mark();\n", O);
        scope_push();
        cur_ret_type_name = f->ret_type_name;
        for (size_t i = 0; i < f->nparams; i++) {
            scope_add_named(f->params[i].name, f->params[i].type,
                            f->params[i].type_name);
            char *pm = mangle_name(f->params[i].name);
            ind(); fprintf(O, "(void)%s;\n", pm);
            tibyan_xfree(pm);
        }
        int mark = pool_mark_id++;
        ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        current_mark_stack[current_mark_sp++] = mark;
        gen_stmts(f->body, f->ret);
        current_mark_sp--;
        scope_pop_release();
        ind(); fputs("tbn_pool_drain_to(__pool_mark_func);\n", O);
        ind(); fputs("tbn_loc = __prev_loc;\n", O);
        ind(); fputs("tbn_call_leave();\n", O);
        if (f->ret != TY_VOID) {
            ind();
            if (f->ret == TY_INT) fputs("return 0;\n", O);
            else if (f->ret == TY_DOUBLE) fputs("return 0.0;\n", O);
            else if (f->ret == TY_BOOL) fputs("return false;\n", O);
            else if (f->ret == TY_STRING) fputs("return tbn_str_new(\"\");\n", O);
            else if (f->ret == TY_LIST) fputs("return tbn_list_new();\n", O);
            else if (f->ret == TY_MAP) fputs("return tbn_map_new();\n", O);
            else if (f->ret == TY_STRUCT) {
                char *sm = mangle_name(f->ret_type_name);
                fprintf(O, "return tbn_default_%s();\n", sm);
                tibyan_xfree(sm);
            }
            else fputs("return tbn_val_int(0);\n", O);
        }
        indent_level = 0;
        fputs("}\n\n", O);
    }
    fputs("int main(int argc, char **argv) {\n", out);
    indent_level = 1;
    ind(); fputs("tbn_argc = argc; tbn_argv = argv;\n", O);
    fputs("#ifdef _WIN32\n", O);
    ind(); fputs("SetConsoleOutputCP(CP_UTF8);\n", O);
    ind(); fputs("SetConsoleCP(CP_UTF8);\n", O);
    fputs("#endif\n", O);
    ind(); fputs("size_t __pool_mark_func = tbn_pool_mark();\n", O);
    scope_push();
    cur_ret_type_name = NULL;
    cur_func_name = "الرئيسية";
    {
        int mark = pool_mark_id++;
        ind(); fprintf(O, "size_t __pool_mark_%d = tbn_pool_mark(); (void)__pool_mark_%d;\n", mark, mark);
        current_mark_stack[current_mark_sp++] = mark;
        for (Stmt *g = prog->globals; g; g = g->next) {
            gen_set_loc(g->file, g->line);
            char *gm = mangle_name(g->name);
            ind(); fprintf(O, "%s = ", gm);
            tibyan_xfree(gm);
            gen_expr_owned_named(g->expr, g->decl_type, g->decl_type_name);
            fputs(";\n", O);
            ind(); fprintf(O, "tbn_pool_drain_to(__pool_mark_%d);\n", mark);
        }
        gen_stmts(prog->stmts, TY_VOID);
        current_mark_sp--;
    }
    scope_pop_release();
    ind(); fputs("tbn_pool_drain_to(__pool_mark_func);\n", O);
    ind(); fputs("return 0;\n", O);
    indent_level = 0;
    fputs("}\n", out);
}
