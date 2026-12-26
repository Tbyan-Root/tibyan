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
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_CARET,
    TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_AND, TK_OR, TK_NOT
} TokenKind;

typedef struct {
    TokenKind kind;
    const char *file;
    int line;
    char *text;     /* identifier / string value */
    int64_t ival;
    double dval;
    Type type;      /* for TK_TYPE */
} Token;

typedef struct {
    Token *toks;
    size_t n, cap;
} TokenList;

TokenList lex_source(const char *file, const char *src);
const char *token_kind_ar(TokenKind k);

#endif
