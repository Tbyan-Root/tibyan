#ifndef TIBYAN_LEXER_H
#define TIBYAN_LEXER_H
#include "ast.h"

typedef enum {
    TK_EOF, TK_IDENT, TK_INT, TK_DOUBLE, TK_STRING,
    TK_VAR, TK_TYPE, TK_TRUE, TK_FALSE, TK_FUNC, TK_RETURN,
    TK_IF, TK_ELSE, TK_WHILE, TK_PRINT, TK_IMPORT, TK_FOREACH, TK_IN, TK_EXTERN,
    TK_BREAK, TK_CONTINUE, TK_CONST, TK_SWITCH, TK_CASE, TK_DEFAULT,
    TK_TRY, TK_CATCH, TK_DO, TK_STRUCT, TK_ENUM, TK_NULL, TK_WRITE, TK_STEP,
    TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE, TK_LBRACKET, TK_RBRACKET,
    TK_COMMA, TK_SEMI, TK_COLON, TK_DOTDOT,
    TK_ASSIGN, TK_ARROW, TK_PERCENT, TK_PLUSEQ, TK_MINUSEQ, TK_STAREQ,
    TK_SLASHEQ, TK_PERCENTEQ, TK_INC, TK_DEC, TK_SHL, TK_SHR,
    TK_AMP, TK_PIPE, TK_TILDE, TK_QUESTION, TK_DOT, TK_INTERP_STRING,
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_CARET, TK_XOR,
    TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_AND, TK_OR, TK_NOT,
    TK_NEWLINE, TK_INDENT, TK_DEDENT, TK_PASS, TK_IF_EXPR
} TokenKind;

typedef struct {
    TokenKind kind;
    const char *file;
    int line;
    int col;        /* عمود بداية الرمز بوحدات UTF-16، يبدأ من ١ */
    char *text;     /* identifier / string value */
    int64_t ival;
    bool int_min_mag; /* المقدار ٢^٦٣ وحده: يصحّ فقط بعد سالب أحادي فيصير أصغر صحيح */
    double dval;
    Type type;      /* for TK_TYPE */
} Token;

typedef struct {
    Token *toks;
    size_t n, cap;
} TokenList;

TokenList lex_source(const char *file, const char *src);
TokenList lex_source_lenient(const char *file, const char *src);
/* الصيغة القديمة (كتل أقواس، ->، &&، $...): المحلّل يقبلها شكلًا حتى
   يستطيع fmt --from-braces تحويل ملف قديم، لكنه يسجّل أول استعمال،
   وtibyan_reject_legacy_syntax (في parser.c) ترفضها قبل فحص الأنواع
   في مسارات run/build/check. أدوات الترحيل تستطيع تصفير السجل. */
void tibyan_legacy_record(const char *file, int line, const char *what);
void tibyan_legacy_reset(void);
bool tibyan_legacy_used(const char **file, int *line, const char **what);
const char *token_kind_ar(TokenKind k);

/* توحيد الاسم: بلا همزات ولا تشكيل، للمقارنة فقط */
void tibyan_norm_ar(const char *in, char *out, size_t cap);
/* مقارنة أسماء بلا همزات ولا تشكيل */
bool tibyan_name_eq(const char *a, const char *b);
/* مسافة التحرير بين اسمين بعد التوحيد، بالحروف لا البايتات: تُستعمل في «هل تقصد» */
int tibyan_name_distance(const char *a, const char *b);
/* عدد حروف النص بترميز UTF-8 */
int tibyan_utf8_count(const char *s);
/* الكلمات المحجوزة كما يعرفها المحلل (لإكمال المحرر) */
size_t tibyan_keyword_count(void);
const char *tibyan_keyword_at(size_t i);

#endif
