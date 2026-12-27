#include "typecheck.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"
#include "stdlib.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Func *find_func(Program *prog, const char *name) {
    for (Func *f = prog->funcs; f; f = f->next)
        if (tibyan_name_eq(f->name, name)) return f;
    return NULL;
}

typedef struct Var {
    char *name; Type type; char *type_name;
    bool is_const; int depth;
    struct Var *next;
} Var;
typedef struct {
    Program *prog;
    Var *vars;
    Type ret;
    char *ret_type_name;
    const char *func_name;
    int depth;
    int loop_depth;
    int switch_depth;
} Checker;
static StructDecl *find_struct(Program *prog, const char *name) {
    if (!name) return NULL;
    for (StructDecl *sd = prog->structs; sd; sd = sd->next)
        if (tibyan_name_eq(sd->name, name)) return sd;
    return NULL;
}
static EnumDecl *find_enum(Program *prog, const char *name) {
    if (!name) return NULL;
    for (EnumDecl *ed = prog->enums; ed; ed = ed->next)
        if (tibyan_name_eq(ed->name, name)) return ed;
    return NULL;
}
/* نوع معلن باسم لا وجود له: الرسالة تقول الحقيقة بحسب ما وجدناه.
   اسم تعداد ليس نوعًا (قيمه تُستعمل مباشرة بلا نوع معلن)، وغير الموجود
   بنية أو تعدادًا يقال له «غير معرّف» بالاسم نفسه لا «لا يناسب بنية». */
static void check_type_exists(Checker *c, const char *file, int line,
                              Type t, const char *tn) {
    if (t != TY_STRUCT) return;
    if (find_struct(c->prog, tn)) return;
    char msg[256];
    if (find_enum(c->prog, tn)) {
        snprintf(msg, sizeof msg,
                 "«%s» اسم تعداد لا نوع: قيم التعداد تُستعمل بلا نوع معلن", tn);
        tibyan_error(file, line, msg,
                     "اكتب: متغير الاسم = القيمة بلا نوع، مثل: متغير ف = صيف");
    }
    snprintf(msg, sizeof msg, "النوع غير معرّف: %s", tn ? tn : "?");
    tibyan_error(file, line, msg,
                 "استخدم نوعًا من الثمانية (صحيح، عشري، نص، قائمة، قاموس، منطقي، أي، فراغ) "
                 "أو عرّف بنية بـ «سجل الاسم:» ثم حقولها بمسافة بادئة؛ "
                 "واسم التعداد ليس نوعًا: قيمه تُستعمل بلا نوع معلن");
}
static void add_var(Checker *c, char *name, Type t, char *tn, bool is_const) {
    Var *v = tibyan_xmalloc(sizeof *v);
    v->name = name; v->type = t; v->type_name = tn;
    v->is_const = is_const; v->depth = c->depth;
    v->next = c->vars; c->vars = v;
}

static bool assignable(Type dst, Type src) {
    return dst == src || dst == TY_ANY || src == TY_ANY ||
           (dst == TY_DOUBLE && src == TY_INT);
}
static bool assignable_named(Type dst, const char *dn, Type src, const char *sn) {
    if (dst == TY_STRUCT || src == TY_STRUCT) {
        if (src == TY_ANY) return false;
        if (dst == TY_ANY) return true; /* بنية تُحزم قاموسًا */
        return dst == TY_STRUCT && src == TY_STRUCT && dn && sn &&
               tibyan_name_eq(dn, sn);
    }
    return assignable(dst, src);
}
static void check_assignable(const char *file, int line, Type dst, Type src, const char *what) {
    if (!assignable(dst, src)) {
        char msg[256];
        snprintf(msg, sizeof msg, "%s: النوع %s لا يناسب %s",
                 what, type_name_ar(src), type_name_ar(dst));
        tibyan_error(file, line, msg,
                     "غيّر نوع المتغير أو حوّل القيمة؛ التحويل الضمني الوحيد هو صحيح إلى عشري");
    }
}
static Var *lookup(Checker *c, const char *name) {
    for (Var *v = c->vars; v; v = v->next)
        if (tibyan_name_eq(v->name, name)) return v;
    return NULL;
}

static Type check_expr(Checker *c, Expr *e) {
    Type t = TY_UNKNOWN;
    /* أحدث تعبير يُفحص هو أقرب موضع للخطأ القادم */
    tibn_diag_hint(e->line, e->col);
    switch (e->kind) {
    case EX_INT: t = TY_INT; break;
    case EX_DOUBLE: t = TY_DOUBLE; break;
    case EX_BOOL: t = TY_BOOL; break;
    case EX_STRING: t = TY_STRING; break;
    case EX_VAR: {
        Var *v = lookup(c, e->str);
        if (!v) {
            char msg[256];
            snprintf(msg, sizeof msg, "متغير غير معرّف: %s", e->str);
            tibyan_error(e->file, e->line, msg,
                         "عرّفه أولًا، مثال: متغير الاسم: صحيح = 0");
        }
        t = v->type;
        e->type_name = v->type_name;
        break;
    }
    case EX_CALL: {
        StructDecl *sd = find_struct(c->prog, e->str);
        if (sd) {
            if (e->nargs != sd->nfields) {
                char msg[256];
                snprintf(msg, sizeof msg, "البنية %s تتوقع %zu حقلًا لكن أُعطيت %zu",
                         e->str, sd->nfields, e->nargs);
                tibyan_error(e->file, e->line, msg,
                             "مرّر قيم الحقول بترتيب تعريفها");
            }
            for (size_t i = 0; i < e->nargs; i++) {
                Type at = check_expr(c, e->args[i]);
                if (!assignable_named(sd->fields[i].type, sd->fields[i].type_name,
                                      at, e->args[i]->type_name))
                    tibyan_error(e->args[i]->file, e->args[i]->line,
                                 "نوع قيمة الحقل لا يناسب تعريفه",
                                 "طابق نوع كل حقل في البنية");
            }
            t = TY_STRUCT;
            e->type_name = sd->name;
            break;
        }
        Func *f = find_func(c->prog, e->str);
        const Builtin *bi = f ? NULL : tibyan_find_builtin(c->prog, e->str);
        if (!f && !bi) {
            /* الرسالة تقول السبب الحقيقي: الوحدة الناقصة إن كان الاسم قياسيًا،
               أو أقرب اسم إن كان خطأً إملائيًا، لا «عرّف الدالة» لكل حالة */
            char msg[300], fix[400];
            const char *owner = tibyan_builtin_lib_of(e->str);
            if (owner) {
                snprintf(msg, sizeof msg, "الدالة %s قياسية في وحدة «%s»", e->str, owner);
                snprintf(fix, sizeof fix, "أضف في أول الملف: استورد \"%s\"", owner);
            } else {
                const char *near_lib = NULL;
                const char *near = tibyan_builtin_nearest(e->str, &near_lib);
                int near_d = near ? tibyan_name_distance(near, e->str) : 1000;
                Func *near_f = NULL;
                for (Func *g = c->prog->funcs; g; g = g->next) {
                    if (tibyan_name_eq(g->name, e->str)) continue;
                    int d = tibyan_name_distance(g->name, e->str);
                    if (d < near_d) { near_d = d; near_f = g; near = NULL; }
                }
                int maxd = tibyan_utf8_count(e->str) >= 6 ? 2 : 1;
                snprintf(msg, sizeof msg, "دالة غير معرّفة: %s", e->str);
                if (near_f && near_d <= maxd)
                    snprintf(fix, sizeof fix,
                             "هل تقصد «%s»؟ معرّفة في هذا الملف: صحّح الاسم", near_f->name);
                else if (near && near_d <= maxd && near_lib)
                    snprintf(fix, sizeof fix,
                             "هل تقصد «%s»؟ قياسية في وحدة «%s»: أضف استورد \"%s\"",
                             near, near_lib, near_lib);
                else if (near && near_d <= maxd)
                    snprintf(fix, sizeof fix, "هل تقصد «%s»؟", near);
                else
                    snprintf(fix, sizeof fix,
                             "عرّف الدالة بـ «دالة» أو استورد ملفها أو مكتبتها القياسية");
            }
            tibyan_error(e->file, e->line, msg, fix);
        }
        size_t want = f ? f->nparams : (size_t)bi->nparams;
        if (e->nargs != want) {
            char msg[256];
            snprintf(msg, sizeof msg, "الدالة %s تتوقع %zu معاملًا لكن أُعطيت %zu",
                     e->str, want, e->nargs);
            tibyan_error(e->file, e->line, msg, "صحّح عدد القيم الممررة للدالة");
        }
        for (size_t i = 0; i < e->nargs; i++) {
            Type at = check_expr(c, e->args[i]);
            if (at == TY_VOID)
                tibyan_error(e->args[i]->file, e->args[i]->line,
                             "معامل من نوع فراغ", "مرّر قيمة حقيقية للدالة");
            Type pt = f ? f->params[i].type : bi->params[i];
            const char *ptn = f ? f->params[i].type_name : NULL;
            if (!assignable_named(pt, ptn, at, e->args[i]->type_name))
                tibyan_error(e->args[i]->file, e->args[i]->line,
                             "نوع المعامل لا يناسب الدالة",
                             "طابق نوع كل معامل مع تعريف الدالة");
        }
        t = f ? f->ret : bi->ret;
        if (f) e->type_name = f->ret_type_name;
        break;
    }
    case EX_NULL:
        t = TY_ANY;
        break;
    case EX_MAP:
        for (size_t i = 0; i < e->nargs; i += 2) {
            Type kt = check_expr(c, e->args[i]);
            Type vt = check_expr(c, e->args[i+1]);
            if (kt != TY_STRING && kt != TY_ANY)
                tibyan_error(e->args[i]->file, e->args[i]->line,
                             "مفتاح القاموس يجب أن يكون نصًا",
                             "اكتب المفتاح بين علامتي اقتباس");
            if (vt == TY_VOID)
                tibyan_error(e->args[i+1]->file, e->args[i+1]->line,
                             "قيمة قاموس من نوع فراغ", "ضع قيمة حقيقية");
        }
        t = TY_MAP;
        break;
    case EX_FIELD: {
        Type a = check_expr(c, e->left);
        if (a == TY_ANY) { t = TY_ANY; break; }
        if (a != TY_STRUCT)
            tibyan_error(e->file, e->line, "الوصول لحقل يحتاج بنية",
                         "استخدم النقطة مع متغير من نوع بنية");
        StructDecl *sd = find_struct(c->prog, e->left->type_name);
        Param *fld = NULL;
        if (sd) for (size_t i = 0; i < sd->nfields; i++)
            if (tibyan_name_eq(sd->fields[i].name, e->str)) fld = &sd->fields[i];
        if (!fld) {
            char msg[256];
            snprintf(msg, sizeof msg, "حقل غير موجود: %s", e->str);
            tibyan_error(e->file, e->line, msg, "تأكد من اسم الحقل في تعريف البنية");
        }
        t = fld->type;
        e->type_name = fld->type_name;
        break;
    }
    case EX_TERNARY: {
        Type ct = check_expr(c, e->left);
        if (ct != TY_BOOL)
            tibyan_error(e->file, e->line, "شرط الاختيار يجب أن يكون منطقيًا",
                         "اكتب: قيمة إذا شرط وإلا قيمة_أخرى");
        Type a = check_expr(c, e->args[0]);
        Type b = check_expr(c, e->args[1]);
        if (a == b) { t = a; e->type_name = e->args[0]->type_name; }
        else if ((a == TY_INT || a == TY_DOUBLE) && (b == TY_INT || b == TY_DOUBLE))
            t = TY_DOUBLE;
        else t = TY_ANY;
        break;
    }
    case EX_SLICE: {
        Type a = check_expr(c, e->left);
        if (a != TY_LIST && a != TY_ANY)
            tibyan_error(e->file, e->line, "الشريحة تحتاج قائمة",
                         "استخدم الشريحة مع قائمة، مثال: ق[1..3]");
        for (size_t i = 0; i < e->nargs; i++)
            if (e->args[i]) {
                Type bt = check_expr(c, e->args[i]);
                if (bt != TY_INT && bt != TY_ANY)
                    tibyan_error(e->file, e->line, "حدود الشريحة أعداد صحيحة",
                                 "اكتب حدودًا صحيحة");
            }
        t = TY_LIST;
        break;
    }
    case EX_LIST:
        for (size_t i = 0; i < e->nargs; i++) {
            Type at = check_expr(c, e->args[i]);
            if (at == TY_VOID)
                tibyan_error(e->args[i]->file, e->args[i]->line,
                             "عنصر قائمة من نوع فراغ", "ضع قيمة حقيقية داخل القائمة");
        }
        t = TY_LIST;
        break;
    case EX_INDEX: {
        Type a = check_expr(c, e->left);
        Type b = check_expr(c, e->right);
        if (a == TY_MAP) {
            if (b != TY_STRING && b != TY_ANY)
                tibyan_error(e->file, e->line, "مفتاح القاموس يجب أن يكون نصًا",
                             "اكتب المفتاح بين علامتي اقتباس");
        } else {
            if (a != TY_LIST && a != TY_STRING && a != TY_ANY)
                tibyan_error(e->file, e->line, "الفهرسة تحتاج قائمة أو نصًا أو قاموسًا",
                             "استخدم الفهرس مع قائمة أو نص أو قاموس");
            if (b != TY_INT && b != TY_ANY)
                tibyan_error(e->file, e->line, "الفهرس يجب أن يكون عددًا صحيحًا",
                             "اكتب فهرسًا صحيحًا يبدأ من 0");
        }
        t = a == TY_STRING ? TY_STRING : TY_ANY;
        break;
    }
    case EX_UNARY: {
        Type a = check_expr(c, e->left);
        if (strcmp(e->str, "!") == 0) {
            if (a != TY_BOOL && a != TY_ANY)
                tibyan_error(e->file, e->line, "النفي يحتاج قيمة منطقية",
                             "استخدم «ليس» مع شرط منطقي، أو «أي» يحمل منطقيًا فيُفحص وقت التشغيل");
            t = TY_BOOL;
        } else if (strcmp(e->str, "~") == 0) {
            if (a != TY_INT && a != TY_ANY)
                tibyan_error(e->file, e->line, "النفي البتي ~ يحتاج عددًا صحيحًا",
                             "استخدم ~ مع صحيح فقط");
            t = TY_INT;
        } else {
            if (a != TY_INT && a != TY_DOUBLE && a != TY_ANY)
                tibyan_error(e->file, e->line, "السالب يحتاج عددًا",
                             "استخدم السالب مع صحيح أو عشري فقط");
            t = a;
        }
        break;
    }
    case EX_BINARY: {
        Type a = check_expr(c, e->left);
        Type b = check_expr(c, e->right);
        const char *op = e->str;
        if (a == TY_VOID || b == TY_VOID)
            tibyan_error(e->file, e->line, "عملية على قيمة من نوع فراغ",
                         "استخدم قيمة حقيقية في طرفي العملية");
        if ((strcmp(op, "&&") == 0 || strcmp(op, "||") == 0) &&
            ((a != TY_BOOL && a != TY_ANY) || (b != TY_BOOL && b != TY_ANY)))
            tibyan_error(e->file, e->line,
                         "العمليات المنطقية تحتاج قيمًا منطقية",
                         "استخدم «و» و«أو» بين شروط منطقية، أو «أي» يحمل منطقيًا فيُفحص وقت التشغيل");
        if (strcmp(op, "في") == 0 || strcmp(op, "ليس_في") == 0) {
            if (b != TY_LIST && b != TY_MAP && b != TY_STRING && b != TY_ANY)
                tibyan_error(e->file, e->line, "«في» تحتاج قائمة أو قاموسًا أو نصًا",
                             "اكتب مثال: س في [١، ٢] أو مفتاح في قاموس");
            if (b == TY_MAP && a != TY_STRING && a != TY_ANY)
                tibyan_error(e->file, e->line, "مفتاح القاموس يجب أن يكون نصًا",
                             "اكتب المفتاح بين علامتي اقتباس");
            if (b == TY_STRING && a != TY_STRING && a != TY_ANY)
                tibyan_error(e->file, e->line, "البحث داخل نص يحتاج نصًا",
                             "اكتب مثال: \"أ\" في \"أحمد\"");
            t = TY_BOOL;
        } else if (a == TY_ANY || b == TY_ANY) {
            if (strcmp(op, "&&") == 0 || strcmp(op, "||") == 0 ||
                strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 ||
                strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
                strcmp(op, ">") == 0 || strcmp(op, ">=") == 0)
                t = TY_BOOL;
            else
                t = TY_ANY;
        } else if (strcmp(op, "%") == 0 || strcmp(op, "&") == 0 ||
                   strcmp(op, "|") == 0 || strcmp(op, "^^") == 0 ||
                   strcmp(op, "<<") == 0 ||
                   strcmp(op, ">>") == 0) {
            if (a != TY_INT || b != TY_INT)
                tibyan_error(e->file, e->line, "هذه العملية تحتاج عددين صحيحين",
                             "استخدم % و & و | و ^^ و << و >> مع صحيح فقط");
            t = TY_INT;
        } else if (a == TY_STRING || b == TY_STRING) {
            if (strcmp(op, "+") == 0 && a == TY_STRING && b == TY_STRING)
                t = TY_STRING;
            else if ((strcmp(op, "==") == 0 || strcmp(op, "!=") == 0 ||
                      strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
                      strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) &&
                     a == TY_STRING && b == TY_STRING)
                t = TY_BOOL;
            else
                tibyan_error(e->file, e->line, "عملية غير صالحة على نص",
                             "النصوص تُدمج بـ + وتُقارن بـ == و < و >");
        } else if (strcmp(op, "&&") == 0 || strcmp(op, "||") == 0) {
            if (a != TY_BOOL || b != TY_BOOL)
                tibyan_error(e->file, e->line, "العمليات المنطقية تحتاج قيمًا منطقية",
                             "استخدم «و» و«أو» بين شروط منطقية");
            t = TY_BOOL;
        } else if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) {
            bool anum = a == TY_INT || a == TY_DOUBLE;
            bool bnum = b == TY_INT || b == TY_DOUBLE;
            if (!((anum && bnum) || (a == TY_BOOL && b == TY_BOOL) ||
                  (a == TY_LIST && b == TY_LIST) || (a == TY_MAP && b == TY_MAP)))
                tibyan_error(e->file, e->line, "لا يمكن مقارنة هذين النوعين",
                             "قارن عددين أو قيمتين منطقيتين أو قائمتين");
            t = TY_BOOL;
        } else if (strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
                   strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) {
            bool anum = a == TY_INT || a == TY_DOUBLE;
            bool bnum = b == TY_INT || b == TY_DOUBLE;
            if (!anum || !bnum)
                tibyan_error(e->file, e->line, "المقارنة تحتاج عددين",
                             "استخدم < و > مع صحيح أو عشري");
            t = TY_BOOL;
        } else {
            bool anum = a == TY_INT || a == TY_DOUBLE;
            bool bnum = b == TY_INT || b == TY_DOUBLE;
            if (!anum || !bnum)
                tibyan_error(e->file, e->line, "العملية الحسابية تحتاج عددين",
                             "استخدم العمليات الحسابية مع صحيح أو عشري");
            t = (a == TY_DOUBLE || b == TY_DOUBLE) ? TY_DOUBLE : TY_INT;
        }
        break;
    }
    }
    e->type = t;
    return t;
}


/* قيمة حالة ثابتة وقت الترجمة للمقارنة وكشف التكرار: عدد صحيح
   (منه أصغر صحيح بسالب حرفي)، أو منطقي، أو نص حرفي. غير الثابت
   لا يُكشف تكراره هنا وتقارنه سلسلة الشروط وقت التشغيل بترتيبه. */
typedef struct {
    bool known;
    int kind; /* ٠ صحيح، ١ منطقي، ٢ نص */
    int64_t i;
    bool b;
    const char *s;
} CaseConst;
static CaseConst case_const(Expr *e) {
    CaseConst v = {false, 0, 0, false, NULL};
    if (!e) return v;
    if (e->kind == EX_INT) { v.known = true; v.kind = 0; v.i = e->ival; }
    else if (e->kind == EX_BOOL) { v.known = true; v.kind = 1; v.b = e->bval; }
    else if (e->kind == EX_STRING) { v.known = true; v.kind = 2; v.s = e->str; }
    else if (e->kind == EX_UNARY && strcmp(e->str, "-") == 0 &&
             e->left && e->left->kind == EX_INT &&
             e->left->ival != INT64_MIN) {
        v.known = true; v.kind = 0; v.i = -e->left->ival;
    }
    return v;
}
static bool case_const_equal(CaseConst a, CaseConst b) {
    if (!a.known || !b.known || a.kind != b.kind) return false;
    if (a.kind == 0) return a.i == b.i;
    if (a.kind == 1) return a.b == b.b;
    return strcmp(a.s, b.s) == 0;
}

/* هل تنتهي قائمة الجمل حتمًا بإرجاع (أو لا تنتهي أبدًا) فلا يسقط
   التنفيذ من آخرها؟ تحليل محافظ: ما لا يثبت يُعدّ سقوطًا ممكنًا. */
static bool stmts_always_return(Stmt *s);
static bool stmt_has_own_break(Stmt *s) {
    for (; s; s = s->next) {
        if (s->kind == ST_BREAK) return true;
        if (s->kind == ST_IF) {
            if (stmt_has_own_break(s->then_body) ||
                stmt_has_own_break(s->else_body)) return true;
        } else if (s->kind == ST_BLOCK || s->kind == ST_TRY) {
            if (stmt_has_own_break(s->then_body) ||
                stmt_has_own_break(s->else_body)) return true;
        }
        /* كسر داخل حلقة/اختر متداخل يخصّ المتداخل لا هذه الحلقة */
    }
    return false;
}
static bool stmt_always_returns(Stmt *s) {
    switch (s->kind) {
    case ST_RETURN:
        return true;
    case ST_BLOCK:
        return stmts_always_return(s->then_body);
    case ST_IF:
        return s->else_body &&
               stmts_always_return(s->then_body) &&
               stmts_always_return(s->else_body);
    case ST_TRY:
        return stmts_always_return(s->then_body) &&
               stmts_always_return(s->else_body);
    case ST_SWITCH: {
        bool has_default = false;
        if (!s->then_body) return false;
        for (Stmt *cs = s->then_body; cs; cs = cs->next) {
            if (!cs->expr) has_default = true;
            if (!stmts_always_return(cs->then_body)) return false;
        }
        return has_default;
    }
    case ST_WHILE:
        /* حلقة لا نهائية بلا كسر لا تسقط من آخرها أبدًا */
        return s->expr && s->expr->kind == EX_BOOL && s->expr->bval &&
               !stmt_has_own_break(s->then_body);
    case ST_DOWHILE:
        return s->expr && s->expr->kind == EX_BOOL && s->expr->bval &&
               !stmt_has_own_break(s->then_body);
    default:
        return false;
    }
}
static bool stmts_always_return(Stmt *s) {
    for (; s; s = s->next)
        if (stmt_always_returns(s)) return true;
    return false;
}

static void check_stmts(Checker *c, Stmt *s);

static void check_block_scoped(Checker *c, Stmt *body) {
    Var *saved = c->vars;
    c->depth++;
    check_stmts(c, body);
    c->depth--;
    c->vars = saved;
}

static void check_one_stmt(Checker *c, Stmt *s) {
    tibn_diag_hint(s->line, s->col);
    {
        switch (s->kind) {
        case ST_VAR: {
            Var *existing = lookup(c, s->name);
            if (existing && existing->depth == c->depth) {
                char msg[256];
                snprintf(msg, sizeof msg, "المتغير %s معرّف من قبل في هذا النطاق", s->name);
                tibyan_error(s->file, s->line, msg, "اختر اسمًا آخر أو احذف التعريف المكرر");
            }
            /* اسم النوع أولًا: «متغير ف: فصل = صيف» الخطأ فيه اسم التعداد
               لا القيمة، فرسالة «النوع صحيح لا يناسب بنية» كانت تضلّل */
            check_type_exists(c, s->file, s->line, s->decl_type, s->decl_type_name);
            if (s->expr) {
                Type t = check_expr(c, s->expr);
                if (t == TY_VOID)
                    tibyan_error(s->file, s->line, "قيمة ابتدائية من نوع فراغ",
                                 "ضع قيمة حقيقية");
                if (s->decl_type == TY_UNKNOWN) {
                    s->decl_type = t;
                    s->decl_type_name = s->expr->type_name;
                } else if (!assignable_named(s->decl_type, s->decl_type_name,
                                             t, s->expr->type_name)) {
                    check_assignable(s->file, s->line, s->decl_type, t,
                                     "قيمة المتغير الابتدائية");
                    tibyan_error(s->file, s->line, "نوع البنية لا يناسب",
                                 "طابق اسم البنية المعلن مع القيمة");
                }
            }
            check_type_exists(c, s->file, s->line, s->decl_type, s->decl_type_name);
            add_var(c, s->name, s->decl_type, s->decl_type_name, s->is_const);
            break;
        }
        case ST_ASSIGN: {
            Var *v = lookup(c, s->name);
            if (!v && s->maybe_decl) {
                /* تعريف ضمني مثل بايثون: س = ٥ يعرّف س بنوع مستنتج،
                   والإسناد التالي لنفس الاسم يغيّر القيمة لا يعرّف من جديد.
                   الإسناد المركّب (+=) لاسم غير موجود يبقى خطأ. */
                Type t = check_expr(c, s->expr);
                if (t == TY_VOID)
                    tibyan_error(s->file, s->line, "قيمة ابتدائية من نوع فراغ",
                                 "ضع قيمة حقيقية");
                s->kind = ST_VAR;
                s->decl_type = t;
                s->decl_type_name = s->expr->type_name;
                check_type_exists(c, s->file, s->line, t, s->decl_type_name);
                add_var(c, s->name, t, s->decl_type_name, false);
                break;
            }
            if (!v) {
                char msg[256];
                snprintf(msg, sizeof msg, "إسناد لمتغير غير معرّف: %s", s->name);
                tibyan_error(s->file, s->line, msg,
                             "عرّفه أولًا بإسناد بسيط: الاسم = قيمة");
            }
            if (v->is_const)
                tibyan_error(s->file, s->line, "لا يمكن تغيير قيمة ثابت",
                             "استخدم «متغير» إذا كانت القيمة ستتغير");
            Type t = check_expr(c, s->expr);
            if (!assignable_named(v->type, v->type_name, t, s->expr->type_name))
                check_assignable(s->file, s->line, v->type, t, "قيمة الإسناد");
            s->decl_type = v->type;
            s->decl_type_name = v->type_name;
            break;
        }
        case ST_PRINT:
        case ST_WRITE:
            /* اطبع وحدها تطبع سطرًا فارغًا مثل print() في بايثون */
            for (size_t i = 0; i < s->nargs; i++) {
                Type t = check_expr(c, s->args[i]);
                if (t == TY_VOID)
                    tibyan_error(s->args[i]->file, s->args[i]->line,
                                 "لا يمكن طباعة قيمة من نوع فراغ",
                                 "اطبع عددًا أو قيمة منطقية أو نصًا");
            }
            break;
        case ST_IF: {
            Type t = check_expr(c, s->expr);
            if (t != TY_BOOL)
                tibyan_error(s->file, s->line, "شرط «لو» يجب أن يكون منطقيًا",
                             "اكتب شرطًا نتيجته صح أو خطأ، مثال: لو س > ٠:");
            check_block_scoped(c, s->then_body);
            if (s->else_body) check_block_scoped(c, s->else_body);
            break;
        }
        case ST_WHILE: {
            Type t = check_expr(c, s->expr);
            if (t != TY_BOOL)
                tibyan_error(s->file, s->line, "شرط «طالما» يجب أن يكون منطقيًا",
                             "اكتب شرطًا نتيجته صح أو خطأ");
            c->loop_depth++;
            check_block_scoped(c, s->then_body);
            c->loop_depth--;
            break;
        }
        case ST_DOWHILE: {
            c->loop_depth++;
            check_block_scoped(c, s->then_body);
            c->loop_depth--;
            Type t = check_expr(c, s->expr);
            if (t != TY_BOOL)
                tibyan_error(s->file, s->line, "شرط «افعل طالما» يجب أن يكون منطقيًا",
                             "اكتب شرطًا نتيجته صح أو خطأ");
            break;
        }
        case ST_BREAK:
            if (c->loop_depth == 0 && c->switch_depth == 0)
                tibyan_error(s->file, s->line, "«كسر» خارج حلقة أو اختر",
                             "استخدم كسر داخل طالما أو لكل أو اختر");
            break;
        case ST_CONTINUE:
            if (c->loop_depth == 0)
                tibyan_error(s->file, s->line, "«استمر» خارج حلقة",
                             "استخدم استمر داخل طالما أو لكل");
            break;
        case ST_SWITCH: {
            Type t = check_expr(c, s->expr);
            if (t != TY_INT && t != TY_STRING && t != TY_ANY && t != TY_BOOL)
                tibyan_error(s->file, s->line, "«اختر» تحتاج صحيحًا أو نصًا",
                             "اختر على عدد صحيح أو نص");
            s->decl_type = t;
            bool seen_default = false;
            c->switch_depth++;
            for (Stmt *cs = s->then_body; cs; cs = cs->next) {
                if (cs->expr) {
                    Type ct = check_expr(c, cs->expr);
                    if (!assignable(t, ct))
                        tibyan_error(cs->file, cs->line, "نوع الحالة لا يناسب «اختر»",
                                     "طابق نوع كل حالة مع القيمة المختارة");
                    CaseConst cv = case_const(cs->expr);
                    for (Stmt *prev = s->then_body; prev != cs; prev = prev->next) {
                        if (prev->expr &&
                            case_const_equal(cv, case_const(prev->expr))) {
                            char msg[512];
                            if (cv.kind == 2)
                                snprintf(msg, sizeof msg,
                                         "حالة مكررة: \"%s\"", cv.s);
                            else if (cv.kind == 1)
                                snprintf(msg, sizeof msg, "حالة مكررة: %s",
                                         cv.b ? "صح" : "خطأ");
                            else {
                                char num[64];
                                tibyan_arabic_number((long long)cv.i,
                                                     num, sizeof num);
                                snprintf(msg, sizeof msg,
                                         "حالة مكررة: %s", num);
                            }
                            tibyan_error(cs->file, cs->line, msg,
                                         "احذف الحالة المكررة أو غيّر قيمتها");
                        }
                    }
                } else {
                    if (seen_default)
                        tibyan_error(cs->file, cs->line, "«افتراضي» مكررة",
                                     "اكتب افتراضي واحدة فقط");
                    seen_default = true;
                }
                check_block_scoped(c, cs->then_body);
            }
            c->switch_depth--;
            break;
        }
        case ST_TRY: {
            check_block_scoped(c, s->then_body);
            Var *saved = c->vars;
            c->depth++;
            add_var(c, s->name, TY_STRING, NULL, true);
            check_stmts(c, s->else_body);
            c->depth--;
            c->vars = saved;
            break;
        }
        case ST_FIELD_ASSIGN: {
            Type a = check_expr(c, s->args[0]);
            if (a == TY_ANY) {
                Type t = check_expr(c, s->expr);
                (void)t;
                s->decl_type = TY_ANY;
                break;
            }
            if (a != TY_STRUCT)
                tibyan_error(s->file, s->line, "الإسناد لحقل يحتاج بنية",
                             "أسند لحقل متغير من نوع بنية");
            StructDecl *sd = find_struct(c->prog, s->args[0]->type_name);
            Param *fld = NULL;
            if (sd) for (size_t i = 0; i < sd->nfields; i++)
                if (tibyan_name_eq(sd->fields[i].name, s->name)) fld = &sd->fields[i];
            if (!fld)
                tibyan_error(s->file, s->line, "حقل غير موجود في البنية",
                             "تأكد من اسم الحقل");
            Type t = check_expr(c, s->expr);
            if (!assignable_named(fld->type, fld->type_name, t, s->expr->type_name))
                tibyan_error(s->file, s->line, "نوع قيمة الحقل لا يناسب تعريفه",
                             "طابق نوع الحقل");
            s->decl_type = fld->type;
            s->decl_type_name = fld->type_name;
            break;
        }
        case ST_CASE:
            break;
        case ST_RETURN:
            if (c->ret == TY_VOID) {
                if (s->expr)
                    tibyan_error(s->file, s->line, "هذه الدالة من نوع فراغ ولا تُرجع قيمة",
                                 "احذف القيمة بعد «الراجع» أو غيّر نوع إرجاع الدالة");
            } else if (!s->expr && c->ret == TY_ANY) {
                /* أرجع وحدها في دالة بلا نوع معلن: ترجع «عدم» مثل بايثون */
            } else {
                if (!s->expr)
                    tibyan_error(s->file, s->line, "الدالة يجب أن تُرجع قيمة",
                                 "اكتب قيمة بعد «الراجع»");
                Type t = check_expr(c, s->expr);
                if (!assignable_named(c->ret, c->ret_type_name, t, s->expr->type_name))
                    check_assignable(s->file, s->line, c->ret, t, "قيمة الإرجاع");
            }
            break;
        case ST_EXPR: {
            Type t = check_expr(c, s->expr);
            (void)t;
            break;
        }
        case ST_BLOCK:
            check_block_scoped(c, s->then_body);
            break;
        case ST_FOREACH: {
            Type t = check_expr(c, s->expr);
            if (s->nargs > 0) { /* range */
                Type e2 = check_expr(c, s->args[0]);
                if ((t != TY_INT && t != TY_ANY) || (e2 != TY_INT && e2 != TY_ANY))
                    tibyan_error(s->file, s->line, "مدى «لكل» يحتاج عددين صحيحين",
                                 "اكتب مثال: لكل ع في ١..٥:");
                if (s->nargs > 1) {
                    Type st = check_expr(c, s->args[1]);
                    if (st != TY_INT && st != TY_ANY)
                        tibyan_error(s->file, s->line, "خطوة «لكل» عدد صحيح",
                                     "اكتب مثال: لكل ع في 1..10 خطوة 2");
                }
            } else if (t != TY_LIST && t != TY_MAP && t != TY_ANY) {
                tibyan_error(s->file, s->line, "«لكل» تحتاج قائمة أو مدى",
                             "اكتب مثال: لكل س في قائمة:");
            }
            Var *saved = c->vars;
            c->depth++;
            add_var(c, s->name, s->decl_type, NULL, false);
            c->loop_depth++;
            check_stmts(c, s->then_body);
            c->loop_depth--;
            c->depth--;
            c->vars = saved;
            break;
        }
        case ST_INDEX_ASSIGN: {
            Type a = check_expr(c, s->args[0]);
            Type b = check_expr(c, s->args[1]);
            Type v = check_expr(c, s->expr);
            if (a == TY_MAP) {
                if (b != TY_STRING && b != TY_ANY)
                    tibyan_error(s->file, s->line, "مفتاح القاموس يجب أن يكون نصًا",
                                 "اكتب المفتاح بين علامتي اقتباس");
            } else {
                if (a != TY_LIST && a != TY_ANY)
                    tibyan_error(s->file, s->line, "الإسناد بالفهرس يحتاج قائمة أو قاموسًا",
                                 "أسند لعنصر قائمة أو مفتاح قاموس");
                if (b != TY_INT && b != TY_ANY)
                    tibyan_error(s->file, s->line, "الفهرس يجب أن يكون عددًا صحيحًا",
                                 "اكتب فهرسًا صحيحًا يبدأ من 0");
            }
            if (v == TY_VOID)
                tibyan_error(s->file, s->line, "قيمة من نوع فراغ", "أسند قيمة حقيقية");
            break;
        }
        }
    }
}

/* المرور على العبارات. في وضع خادم اللغة كل عبارة نقطة استرداد: خطأ في
   واحدة يُسجَّل ويُكمَل بالتي بعدها، بدل التوقف عند أول خطأ في الملف.
   نطاق المتغيرات وعمق الكتل يُستعادان بعد كل قفزة حتى لا يتسرّب تعريف. */
static void check_stmts(Checker *c, Stmt *head) {
    Stmt *volatile s = head;
    while (s) {
        Stmt *next = s->next;
        if (tibn_diag_active()) {
            TbnDiagFrame frame;
            int volatile depth = c->depth, loop = c->loop_depth,
                           sw = c->switch_depth;
            Var *volatile vars = c->vars;
            volatile bool recovered = false;
            tibn_diag_hint(s->line, 0);
            tibn_diag_push_frame(&frame);
            if (setjmp(frame.jb) != 0) recovered = true;
            else check_one_stmt(c, s);
            tibn_diag_pop_frame(&frame);
            /* الاستعادة عند القفزة وحدها: في المسار السليم تعريفات
               العبارة تبقى للعبارات التالية، وإلا اختفت كل متغيرات النطاق */
            if (recovered) {
                c->depth = depth; c->loop_depth = loop; c->switch_depth = sw;
                c->vars = vars;
            }
        } else {
            check_one_stmt(c, s);
        }
        s = next;
    }
}

static void add_globals(Checker *c) {
    for (EnumDecl *ed = c->prog->enums; ed; ed = ed->next)
        for (size_t i = 0; i < ed->nvalues; i++)
            add_var(c, ed->values[i], TY_INT, NULL, true);
    for (Stmt *g = c->prog->globals; g; g = g->next)
        add_var(c, g->name, g->decl_type, g->decl_type_name, true);
}
void typecheck_program(Program *prog) {
    tibyan_reject_legacy_syntax();
    /* ثوابت عامة: فحص قيمها أولًا (قد تعتمد على ثوابت سابقة) */
    {
        Checker gc = {prog, NULL, TY_VOID, NULL, NULL, 0, 0, 0};
        for (EnumDecl *ed = prog->enums; ed; ed = ed->next)
            for (size_t i = 0; i < ed->nvalues; i++)
                add_var(&gc, ed->values[i], TY_INT, NULL, true);
        for (Stmt *g = prog->globals; g; g = g->next) {
            if (lookup(&gc, g->name))
                tibyan_error(g->file, g->line, "ثابت عام مكرر الاسم",
                             "اختر اسمًا آخر للثابت");
            check_type_exists(&gc, g->file, g->line, g->decl_type, g->decl_type_name);
            Type t = check_expr(&gc, g->expr);
            if (g->decl_type == TY_UNKNOWN) {
                g->decl_type = t;
                g->decl_type_name = g->expr->type_name;
            } else if (!assignable_named(g->decl_type, g->decl_type_name,
                                         t, g->expr->type_name))
                check_assignable(g->file, g->line, g->decl_type, t, "قيمة الثابت");
            add_var(&gc, g->name, g->decl_type, g->decl_type_name, true);
        }
        for (StructDecl *sd = prog->structs; sd; sd = sd->next)
            for (size_t i = 0; i < sd->nfields; i++)
                check_type_exists(&gc, sd->fields[i].file, sd->fields[i].line,
                                  sd->fields[i].type, sd->fields[i].type_name);
    }
    for (Func *f = prog->funcs; f; f = f->next) {
        for (Func *g = f->next; g; g = g->next) {
            if (tibyan_name_eq(f->name, g->name)) {
                char msg[256];
                snprintf(msg, sizeof msg, "الدالة %s معرّفة مرتين", f->name);
                tibyan_error(g->file, g->line, msg, "احذف أحد التعريفين أو غيّر اسم أحدهما");
            }
        }
    }
    for (Func *volatile f = prog->funcs; f; f = f->next) {
        if (f->extern_symbol) {
            if (f->ret == TY_LIST || f->ret == TY_ANY || f->ret == TY_MAP || f->ret == TY_STRUCT)
                tibyan_error(f->file, f->line,
                             "الدالة الخارجية لا تُرجع قائمة أو أي",
                             "استخدم صحيح أو عشري أو منطقي أو نص أو فراغ");
            for (size_t i = 0; i < f->nparams; i++)
                if (f->params[i].type == TY_LIST || f->params[i].type == TY_ANY ||
                    f->params[i].type == TY_MAP || f->params[i].type == TY_STRUCT)
                    tibyan_error(f->params[i].file, f->params[i].line,
                                 "معامل الدالة الخارجية لا يكون قائمة أو أي",
                                 "استخدم صحيح أو عشري أو منطقي أو نص");
            continue;
        }
        Checker c = {prog, NULL, f->ret, f->ret_type_name, f->name, 0, 0, 0};
        tibn_diag_hint(f->line, 0);
        add_globals(&c);
        check_type_exists(&c, f->file, f->line, f->ret, f->ret_type_name);
        for (size_t i = 0; i < f->nparams; i++) {
            /* المعامل يحجب المتغير العام الذي يحمل الاسم نفسه، وهو مسموح؛
               الممنوع أن يتكرر اسمان بين معاملات الدالة نفسها */
            for (size_t j = 0; j < i; j++)
                if (tibyan_name_eq(f->params[j].name, f->params[i].name))
                    tibyan_error(f->params[i].file, f->params[i].line,
                                 "اسم معامل مكرر", "اختر أسماء مختلفة للمعاملات");
            tibn_diag_hint(f->params[i].line, f->params[i].col);
            check_type_exists(&c, f->params[i].file, f->params[i].line,
                              f->params[i].type, f->params[i].type_name);
            add_var(&c, f->params[i].name, f->params[i].type,
                    f->params[i].type_name, false);
        }
        Func *volatile ff = f;
        {
            TbnDiagFrame frame;
            tibn_diag_push_frame(&frame);
            if (!tibn_diag_active() || setjmp(frame.jb) == 0) {
                check_stmts(&c, ff->body);
                if (ff->ret != TY_VOID && ff->ret != TY_ANY &&
                    !stmts_always_return(ff->body)) {
                    char msg[512];
                    snprintf(msg, sizeof msg,
                             "الدالة %s يجب أن تُرجع قيمة من نوع %s على كل مسار، "
                             "لكنها قد تنتهي دون «الراجع»",
                             ff->name, type_name_ar(ff->ret));
                    tibyan_error(ff->file, ff->line, msg,
                                 "أضف «أرجع قيمة» في نهاية الدالة أو في كل فرع من فروعها");
                }
            }
            tibn_diag_pop_frame(&frame);
        }
    }
    Checker main_c = {prog, NULL, TY_VOID, NULL, NULL, 0, 0, 0};
    add_globals(&main_c);
    check_stmts(&main_c, prog->stmts);
}
