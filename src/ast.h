#ifndef TIBYAN_AST_H
#define TIBYAN_AST_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum { TY_INT, TY_DOUBLE, TY_BOOL, TY_VOID, TY_STRING, TY_LIST, TY_ANY, TY_MAP, TY_STRUCT, TY_UNKNOWN } Type;

static inline const char *type_name_ar(Type t) {
    switch (t) {
    case TY_INT: return "صحيح";
    case TY_DOUBLE: return "عشري";
    case TY_BOOL: return "منطقي";
    case TY_VOID: return "فراغ";
    case TY_STRING: return "نص";
    case TY_LIST: return "قائمة";
    case TY_ANY: return "أي";
    case TY_MAP: return "قاموس";
    case TY_STRUCT: return "بنية";
    default: return "غير معروف";
    }
}

typedef enum {
    EX_INT, EX_DOUBLE, EX_BOOL, EX_STRING, EX_VAR, EX_CALL,
    EX_UNARY, EX_BINARY, EX_LIST, EX_INDEX, EX_MAP, EX_FIELD, EX_TERNARY, EX_NULL, EX_SLICE
} ExprKind;

typedef struct Expr Expr;
struct Expr {
    ExprKind kind;
    Type type;
    char *type_name; /* struct name when type == TY_STRUCT */
    const char *file;
    int line;
    int col;            /* عمود بداية التعبير بوحدات UTF-16 (١)، للتشخيص */
    int64_t ival;
    double dval;
    bool bval;
    char *str;          /* string literal or identifier or operator */
    Expr *left, *right;
    Expr **args;
    size_t nargs, capargs;
};

typedef enum {
    ST_VAR, ST_ASSIGN, ST_PRINT, ST_IF, ST_WHILE, ST_RETURN, ST_EXPR, ST_BLOCK,
    ST_FOREACH, ST_INDEX_ASSIGN, ST_BREAK, ST_CONTINUE, ST_SWITCH, ST_CASE,
    ST_DOWHILE, ST_TRY, ST_WRITE, ST_FIELD_ASSIGN
} StmtKind;

typedef struct Stmt Stmt;
struct Stmt {
    StmtKind kind;
    const char *file;
    int line;
    int col;            /* عمود بداية العبارة بوحدات UTF-16 (١)، للتشخيص */
    char *name;         /* variable name */
    Type decl_type;
    char *decl_type_name;
    bool is_const;
    bool maybe_decl;   /* إسناد بسيط: تعريف ضمني إن لم يوجد الاسم (سهولة بايثون) */
    Expr *expr;         /* init / value / condition / return / print args in args */
    Expr **args;        /* print arguments */
    size_t nargs, capargs;
    Stmt *then_body;    /* if / while / block */
    Stmt *else_body;
    Stmt *next;
};

typedef struct {
    char *name;
    Type type;
    char *type_name;
    const char *file;
    int line;
    int col;
} Param;

typedef struct StructDecl StructDecl;
struct StructDecl {
    char *name;
    Param *fields;
    size_t nfields, capfields;
    const char *file;
    int line;
    StructDecl *next;
};
typedef struct EnumDecl EnumDecl;
struct EnumDecl {
    char *name;
    char **values;
    size_t nvalues, capvalues;
    const char *file;
    int line;
    EnumDecl *next;
};

typedef struct Func Func;
struct Func {
    char *name;
    Type ret;
    char *ret_type_name;
    Param *params;
    size_t nparams, capparams;
    Stmt *body;
    const char *file;
    int line;
    char *extern_symbol; /* non-NULL for خارجي (FFI) */
    Func *next;
};

typedef struct Import Import;
struct Import {
    char *module;
    const char *file;
    int line;
    Import *next;
};

typedef struct {
    Func *funcs;
    Stmt *stmts;
    Import *imports;
    char **libs;      /* imported standard libraries */
    size_t nlibs, caplibs;
    StructDecl *structs;
    EnumDecl *enums;
    Stmt *globals;    /* top-level ثابت declarations */
} Program;

/* أقصى عمق تداخل كتل: المحلل المعجمي يرفض أي بادئة أعمق، ومصفوفات
   المحلل وتوليد الكود كلها تُحجز بهذا الحجم. أي كتابة بعد الحد انهيار،
   فالحد الواحد يربط الرفض بالحجز بدل أن يتصادفوا. */
#define TIBYAN_MAX_NEST 128

/* Arabic fatal error: file, line, what is wrong, how to fix. Never returns. */
void tibyan_error(const char *file, int line, const char *what, const char *fix);
/* يكتب العدد بالأرقام العربية المشرقية ٠١٢٣ في out */
void tibyan_arabic_number(long long v, char *out, size_t cap);
void *tibyan_xmalloc(size_t n);
void *tibyan_xrealloc(void *p, size_t n);
void tibyan_xfree(void *p);
/* سجل تتبع تخصيصات المترجم: يُفعَّل قبل الترجمة ويُحرَّر كله بعدها،
   فلا يتسرب شيء حتى لو صار المترجم خادم لغة يعيش طويلًا */
void tibyan_arena_begin(void);
void tibyan_arena_end(void);
char *tibyan_xstrdup(const char *s);
char *tibyan_xstrndup(const char *s, size_t n);

#endif
