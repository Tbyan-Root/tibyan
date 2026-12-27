#ifndef TIBYAN_DIAG_H
#define TIBYAN_DIAG_H
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>

/* جمع التشخيصات بدل الموت عند أول خطأ — لخادم اللغة (tibyan lsp).
   الوضع الافتراضي للمترجم لا يتغير: tibyan_error يطبع ويخرج كما كان.
   حين يُفعَّل الجمع، كل خطأ يُسجَّل ثم يقفز إلى أقرب نقطة استرداد
   سجّلها المستدعي، فيكمل المحلل والمدقق ويُبلَّغ عن أكثر من خطأ. */
typedef struct {
    const char *file;
    int line;      /* يبدأ من ١ */
    int col;       /* عمود UTF-16 يبدأ من ١، أو ٠ = مجهول */
    int severity;  /* TBN_SEV_ERROR أو TBN_SEV_WARNING */
    const char *what;
    const char *fix;
} TbnDiag;

enum { TBN_SEV_ERROR = 1, TBN_SEV_WARNING = 2 };

/* إطار استرداد: يُحجز على مكدس المستدعي، ويُدفع قبل setjmp */
typedef struct TbnDiagFrame {
    jmp_buf jb;
    struct TbnDiagFrame *prev;
} TbnDiagFrame;

void tibn_diag_begin(void);
void tibn_diag_end(void);
bool tibn_diag_active(void);
void tibn_diag_add(int severity, const char *file, int line, int col,
                   const char *what, const char *fix);
size_t tibn_diag_count(void);
const TbnDiag *tibn_diag_at(size_t i);
void tibn_diag_clear(void);
/* موضع تقديري للخطأ التالي: يُستعمل حين لا يعرف موضع الخطأ عموده */
void tibn_diag_hint(int line, int col);
int tibn_diag_hint_col(int line);
void tibn_diag_push_frame(TbnDiagFrame *f);
void tibn_diag_pop_frame(TbnDiagFrame *f);
jmp_buf *tibn_diag_jmp(void);

#endif
