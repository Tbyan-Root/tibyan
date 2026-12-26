/* ---- خيوط: pthreads الجاهزة تحت، والسطح بتبيان ----
   القاعدة: كل خيط له ذاكرته وعداداته (TBN_TLS)، فلا قيمة مشتركة يتنافس عليها خيطان.
   الكلام بين الخيوط بطابور رسائل نصية فقط، وهذا يمنع التسابق من أصله. */
#ifdef _WIN32
/* الخيوط على ويندوز تحتاج طبقة أخرى؛ نعلنها بوضوح بدل أن نُخفيها */
static TBN_UNUSED int64_t tbn_thread_spawn(TbnString *name) {
    (void)name;
    tbn_runtime_error("الخيوط غير مدعومة على ويندوز في هذه النسخة",
                      "شغّل البرنامج على لينكس أو ماك، أو استخدم التزامن في خيط واحد بـ poll");
    return 0;
}
static TBN_UNUSED bool tbn_thread_join(int64_t h) { (void)h; return false; }
static TBN_UNUSED int64_t tbn_thread_cores(void) { return 1; }
static TBN_UNUSED int64_t tbn_queue_new(void) { return 0; }
static TBN_UNUSED bool tbn_queue_send(int64_t q, TbnString *m) { (void)q; (void)m; return false; }
static TBN_UNUSED TbnString *tbn_queue_recv(int64_t q) { (void)q; return tbn_str_new(""); }
static TBN_UNUSED bool tbn_queue_close(int64_t q) { (void)q; return false; }
#else
#include <pthread.h>
#include <unistd.h>
#include <errno.h>

typedef void (*tbn_thread_fn)(void);
typedef struct { const char *name; tbn_thread_fn fn; } TbnThreadEntry;
/* يولّدها المترجم في نهاية البرنامج: أسماء دوال تبيان التي بلا معاملات */
extern const TbnThreadEntry tbn_thread_fns[];
extern const int tbn_thread_fn_count;

#define TBN_MAX_THREADS 64
#define TBN_MAX_QUEUES 32

static pthread_mutex_t tbn_th_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t tbn_threads[TBN_MAX_THREADS];
static bool tbn_thread_used[TBN_MAX_THREADS];

typedef struct {
    pthread_mutex_t m;
    pthread_cond_t c;
    char **items;
    size_t len, cap, head;
    bool closed;
} TbnQueue;
static TbnQueue tbn_queues[TBN_MAX_QUEUES];
static bool tbn_queue_ready = false;

static TBN_UNUSED void tbn_queues_init(void) {
    pthread_mutex_lock(&tbn_th_lock);
    if (!tbn_queue_ready) {
        for (int i = 0; i < TBN_MAX_QUEUES; i++) {
            pthread_mutex_init(&tbn_queues[i].m, NULL);
            pthread_cond_init(&tbn_queues[i].c, NULL);
            tbn_queues[i].items = NULL;
            tbn_queues[i].len = tbn_queues[i].cap = tbn_queues[i].head = 0;
            tbn_queues[i].closed = false;
        }
        tbn_queue_ready = true;
    }
    pthread_mutex_unlock(&tbn_th_lock);
}

static void *tbn_thread_trampoline(void *arg) {
    tbn_thread_fn fn = (tbn_thread_fn)arg;
    if (fn) fn();
    return NULL;
}

/* تشغيل دالة تبيان بلا معاملات في خيط جديد: يعيد مقبضًا أو صفرًا */
static TBN_UNUSED int64_t tbn_thread_spawn(TbnString *name) {
    if (!name) tbn_null_error();
    tbn_thread_fn fn = NULL;
    for (int i = 0; i < tbn_thread_fn_count; i++) {
        if (strcmp(tbn_thread_fns[i].name, name->data) == 0) { fn = tbn_thread_fns[i].fn; break; }
    }
    if (!fn) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا توجد دالة بلا معاملات باسم «%s»", name->data);
        tbn_runtime_error(msg, "اكتب اسم الدالة كما عرّفتها، وتأكد أنها بلا معاملات: دالة اسمها():");
        return 0;
    }
    pthread_mutex_lock(&tbn_th_lock);
    int slot = -1;
    for (int i = 0; i < TBN_MAX_THREADS; i++) if (!tbn_thread_used[i]) { slot = i; break; }
    if (slot < 0) { pthread_mutex_unlock(&tbn_th_lock); tbn_runtime_error("بلغت حد الخيوط في وقت واحد", "أغلق خيوطك بـ انتظر_خيط قبل تشغيل غيرها"); return 0; }
    if (pthread_create(&tbn_threads[slot], NULL, tbn_thread_trampoline, (void *)fn) != 0) {
        pthread_mutex_unlock(&tbn_th_lock);
        tbn_runtime_error("تعذّر إنشاء خيط جديد", "تأكد من موارد النظام، أو قلّل عدد الخيوط");
        return 0;
    }
    tbn_thread_used[slot] = true;
    pthread_mutex_unlock(&tbn_th_lock);
    return (int64_t)slot + 1;
}

/* الانتظار حتى ينتهي الخيط، ثم تحرير مكانه */
static TBN_UNUSED bool tbn_thread_join(int64_t h) {
    if (h < 1 || h > TBN_MAX_THREADS || !tbn_thread_used[h - 1]) return false;
    pthread_join(tbn_threads[h - 1], NULL);
    pthread_mutex_lock(&tbn_th_lock);
    tbn_thread_used[h - 1] = false;
    pthread_mutex_unlock(&tbn_th_lock);
    return true;
}

static TBN_UNUSED int64_t tbn_thread_cores(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int64_t)n : 1;
}

/* طابور رسائل: قناة نصية بين خيطين */
static TBN_UNUSED int64_t tbn_queue_new(void) {
    tbn_queues_init();
    pthread_mutex_lock(&tbn_th_lock);
    int slot = -1;
    for (int i = 0; i < TBN_MAX_QUEUES; i++) {
        if (tbn_queues[i].items == NULL) { slot = i; break; } /* مكان محرَّر بـ قناة_أغلق */
    }
    if (slot >= 0) {
        tbn_queues[slot].len = tbn_queues[slot].cap = tbn_queues[slot].head = 0;
        tbn_queues[slot].closed = false;
        tbn_queues[slot].items = (char **)tbn_xmalloc(sizeof(char *));
        tbn_queues[slot].cap = 1;
    }
    pthread_mutex_unlock(&tbn_th_lock);
    if (slot < 0) tbn_runtime_error("بلغت حد الطوابير المفتوحة", "أغلق قناة قديمة بـ أغلق_قناة");
    return (int64_t)slot + 1;
}

static TBN_UNUSED bool tbn_queue_send(int64_t q, TbnString *msg) {
    if (!msg) tbn_null_error();
    if (q < 1 || q > TBN_MAX_QUEUES) return false;
    TbnQueue *qq = &tbn_queues[q - 1];
    char *copy = (char *)tbn_xmalloc(msg->len + 1);
    memcpy(copy, msg->data, msg->len + 1);
    pthread_mutex_lock(&qq->m);
    if (qq->len == qq->cap) {
        size_t ncap = qq->cap ? qq->cap * 2 : 8;
        char **grown = (char **)realloc(qq->items, ncap * sizeof(char *));
        if (!grown) { pthread_mutex_unlock(&qq->m); free(copy); return false; }
        qq->items = grown;
        qq->cap = ncap;
    }
    qq->items[(qq->head + qq->len) % qq->cap] = copy;
    qq->len++;
    pthread_cond_signal(&qq->c);
    pthread_mutex_unlock(&qq->m);
    return true;
}

/* استقبال رسالة، وينتظر لو الطابور فاضي. يعيد نصًا فارغًا لو أُغلق الطابور */
static TBN_UNUSED TbnString *tbn_queue_recv(int64_t q) {
    if (q < 1 || q > TBN_MAX_QUEUES) return tbn_str_new("");
    TbnQueue *qq = &tbn_queues[q - 1];
    pthread_mutex_lock(&qq->m);
    while (qq->len == 0 && !qq->closed) pthread_cond_wait(&qq->c, &qq->m);
    if (qq->len == 0) { pthread_mutex_unlock(&qq->m); return tbn_str_new(""); }
    char *msg = qq->items[qq->head];
    qq->head = (qq->head + 1) % qq->cap;
    qq->len--;
    pthread_mutex_unlock(&qq->m);
    TbnString *out = tbn_str_new(msg);
    free(msg);
    return out;
}

static TBN_UNUSED bool tbn_queue_close(int64_t q) {
    if (q < 1 || q > TBN_MAX_QUEUES) return false;
    TbnQueue *qq = &tbn_queues[q - 1];
    pthread_mutex_lock(&qq->m);
    qq->closed = true;
    for (size_t i = 0; i < qq->len; i++) free(qq->items[(qq->head + i) % qq->cap]);
    qq->len = 0;
    free(qq->items);
    qq->items = NULL;
    qq->cap = 0;
    qq->head = 0;
    pthread_cond_broadcast(&qq->c);
    pthread_mutex_unlock(&qq->m);
    return true;
}
#endif
