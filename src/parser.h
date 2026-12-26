#ifndef TIBYAN_PARSER_H
#define TIBYAN_PARSER_H
#include "lexer.h"
Program *parse_tokens(TokenList toks);
/* يرفض أول استعمال مسجّل للصيغة القديمة بخطأ عربي يدل على
   tibyan fmt --from-braces. يُستدعى قبل فحص الأنواع وتوليد الكود،
   ولا يستدعيه fmt فيبقى الترحيل ممكنًا. */
void tibyan_reject_legacy_syntax(void);
#endif
