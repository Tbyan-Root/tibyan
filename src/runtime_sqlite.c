/* ---- قاعدة: SQLite الجاهزة تحت السطح، والواجهة كلها بتبيان ----
   لا نعيد كتابة محرك SQL. نستدعي مكتبة SQLite المثبّتة في النظام،
   وهذه تعريفات الواجهة التي نحتاجها فقط، مطابقة لواجهة SQLite 3 المستقرة،
   حتى لا يحتاج الطالب حزمة تطوير إضافية. */
#ifndef TBN_SQLITE_DECLS
#define TBN_SQLITE_DECLS
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef void (*tbn_sqlite_destructor)(void *);
#define TBN_SQLITE_OK 0
#define TBN_SQLITE_ROW 100
#define TBN_SQLITE_DONE 101
#define TBN_SQLITE_INTEGER 1
#define TBN_SQLITE_FLOAT 2
#define TBN_SQLITE_TEXT 3
#define TBN_SQLITE_BLOB 4
#define TBN_SQLITE_NULL 5
#define TBN_SQLITE_TRANSIENT ((tbn_sqlite_destructor)-1)
#define TBN_SQLITE_RWCREATE (0x00000002 | 0x00000004 | 0x00010000)
int sqlite3_open_v2(const char *path, sqlite3 **out, int flags, const char *vfs);
int sqlite3_close_v2(sqlite3 *db);
int sqlite3_busy_timeout(sqlite3 *db, int ms);
const char *sqlite3_errmsg(sqlite3 *db);
int sqlite3_prepare_v2(sqlite3 *db, const char *sql, int n, sqlite3_stmt **out, const char **tail);
int sqlite3_step(sqlite3_stmt *st);
int sqlite3_finalize(sqlite3_stmt *st);
int sqlite3_bind_parameter_count(sqlite3_stmt *st);
int sqlite3_bind_int64(sqlite3_stmt *st, int idx, int64_t v);
int sqlite3_bind_double(sqlite3_stmt *st, int idx, double v);
int sqlite3_bind_text(sqlite3_stmt *st, int idx, const char *v, int n, tbn_sqlite_destructor d);
int sqlite3_bind_null(sqlite3_stmt *st, int idx);
int sqlite3_column_count(sqlite3_stmt *st);
const char *sqlite3_column_name(sqlite3_stmt *st, int col);
int sqlite3_column_type(sqlite3_stmt *st, int col);
int64_t sqlite3_column_int64(sqlite3_stmt *st, int col);
double sqlite3_column_double(sqlite3_stmt *st, int col);
const unsigned char *sqlite3_column_text(sqlite3_stmt *st, int col);
int sqlite3_column_bytes(sqlite3_stmt *st, int col);
int64_t sqlite3_last_insert_rowid(sqlite3 *db);
int sqlite3_changes(sqlite3 *db);
const char *sqlite3_libversion(void);
#endif

#define TBN_DB_SLOTS 16
static sqlite3 *tbn_db_slots[TBN_DB_SLOTS];
static char tbn_db_error[512];

static TBN_UNUSED void tbn_db_set_error(const char *msg) {
    snprintf(tbn_db_error, sizeof tbn_db_error, "%s", msg ? msg : "خطأ غير معروف");
}
static TBN_UNUSED const char *tbn_db_error_text(void) {
    return tbn_db_error[0] ? tbn_db_error : "لا خطأ";
}
static TBN_UNUSED sqlite3 *tbn_db_at(int64_t h) {
    if (h < 1 || h > TBN_DB_SLOTS || !tbn_db_slots[h - 1]) {
        tbn_db_set_error("القاعدة غير مفتوحة");
        return NULL;
    }
    return tbn_db_slots[h - 1];
}

/* فتح قاعدة: يعيد مقبضًا أكبر من صفر، أو صفر عند الفشل */
static TBN_UNUSED int64_t tbn_db_open(TbnString *path) {
    if (!path) tbn_null_error();
    int slot = -1;
    for (int i = 0; i < TBN_DB_SLOTS; i++) if (!tbn_db_slots[i]) { slot = i; break; }
    if (slot < 0) { tbn_db_set_error("بلغت حد القواعد المفتوحة في وقت واحد"); return 0; }
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2(path->data, &db, TBN_SQLITE_RWCREATE, NULL);
    if (rc != TBN_SQLITE_OK) {
        if (db) { tbn_db_set_error(sqlite3_errmsg(db)); sqlite3_close_v2(db); }
        else tbn_db_set_error("تعذّر فتح ملف القاعدة");
        return 0;
    }
    sqlite3_busy_timeout(db, 5000);
    tbn_db_slots[slot] = db;
    tbn_db_set_error("");
    return (int64_t)slot + 1;
}
static TBN_UNUSED bool tbn_db_close(int64_t h) {
    sqlite3 *db = tbn_db_at(h);
    if (!db) return false;
    int rc = sqlite3_close_v2(db);
    if (rc != TBN_SQLITE_OK) { tbn_db_set_error("تعذّر إغلاق القاعدة، تأكد من إغلاق كل الاستعلامات"); return false; }
    tbn_db_slots[h - 1] = NULL;
    return true;
}
static TBN_UNUSED TbnString *tbn_db_error_of(int64_t h) {
    sqlite3 *db = tbn_db_at(h);
    if (db && sqlite3_errmsg(db)) return tbn_str_new(sqlite3_errmsg(db));
    return tbn_str_new(tbn_db_error_text());
}
static TBN_UNUSED TbnString *tbn_db_version(void) {
    const char *v = sqlite3_libversion();
    return tbn_str_new(v ? v : "");
}
static TBN_UNUSED int64_t tbn_db_last_id(int64_t h) {
    sqlite3 *db = tbn_db_at(h);
    return db ? (int64_t)sqlite3_last_insert_rowid(db) : 0;
}
static TBN_UNUSED int64_t tbn_db_changes(int64_t h) {
    sqlite3 *db = tbn_db_at(h);
    return db ? (int64_t)sqlite3_changes(db) : 0;
}

/* ربط قيم الاستعلام: صحيح أو عشري أو منطقي أو نص أو عدم */
static TBN_UNUSED bool tbn_db_bind(sqlite3_stmt *st, TbnList *params) {
    if (!params) return true;
    int marks = sqlite3_bind_parameter_count(st);
    if ((int64_t)params->len > (int64_t)marks) {
        tbn_db_set_error("عدد القيم أكبر من عدد علامات الاستفهام في الاستعلام");
        return false;
    }
    for (size_t i = 0; i < params->len; i++) {
        TbnValue v = params->items[i];
        int idx = (int)i + 1;
        int rc = TBN_SQLITE_OK;
        switch (v.tag) {
        case 0: rc = sqlite3_bind_int64(st, idx, v.i); break;
        case 1: rc = sqlite3_bind_double(st, idx, v.d); break;
        case 2: rc = sqlite3_bind_int64(st, idx, v.b ? 1 : 0); break;
        case 3: rc = sqlite3_bind_text(st, idx, v.s ? v.s->data : "", v.s ? (int)v.s->len : 0, TBN_SQLITE_TRANSIENT); break;
        case 6: rc = sqlite3_bind_null(st, idx); break;
        default:
            tbn_db_set_error("القيم المسموحة في الاستعلام: صحيح، عشري، منطقي، نص، أو عدم");
            return false;
        }
        if (rc != TBN_SQLITE_OK) { tbn_db_set_error("تعذّر ربط إحدى القيم"); return false; }
    }
    return true;
}

/* تنفيذ أوامر بلا قيم: إنشاء جدول، إدراج، تعديل، حذف (يمكن عدة أوامر في نص واحد) */
static TBN_UNUSED bool tbn_db_exec(int64_t h, TbnString *sql) {
    sqlite3 *db = tbn_db_at(h);
    if (!db || !sql) return false;
    const char *tail = sql->data;
    while (tail && *tail) {
        sqlite3_stmt *st = NULL;
        const char *next = NULL;
        if (sqlite3_prepare_v2(db, tail, -1, &st, &next) != TBN_SQLITE_OK) {
            tbn_db_set_error(sqlite3_errmsg(db));
            if (st) sqlite3_finalize(st);
            return false;
        }
        if (st) {
            int rc = sqlite3_step(st);
            if (rc != TBN_SQLITE_DONE && rc != TBN_SQLITE_ROW) {
                tbn_db_set_error(sqlite3_errmsg(db));
                sqlite3_finalize(st);
                return false;
            }
            sqlite3_finalize(st);
        }
        if (!next || next == tail) break;
        tail = next;
    }
    return true;
}

/* تنفيذ أمر واحد بقيم، بلا صفوف نتيجة */
static TBN_UNUSED bool tbn_db_run(int64_t h, TbnString *sql, TbnList *params) {
    sqlite3 *db = tbn_db_at(h);
    if (!db || !sql) return false;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, sql->data, -1, &st, NULL) != TBN_SQLITE_OK) {
        tbn_db_set_error(sqlite3_errmsg(db));
        if (st) sqlite3_finalize(st);
        return false;
    }
    if (!tbn_db_bind(st, params)) { sqlite3_finalize(st); return false; }
    int rc = sqlite3_step(st);
    if (rc != TBN_SQLITE_DONE && rc != TBN_SQLITE_ROW) {
        tbn_db_set_error(sqlite3_errmsg(db));
        sqlite3_finalize(st);
        return false;
    }
    sqlite3_finalize(st);
    return true;
}

/* صف واحد من النتيجة كقاموس: اسم العمود -> القيمة */
static TBN_UNUSED TbnValue tbn_db_row(sqlite3_stmt *st) {
    TbnMap *row = tbn_map_new();
    int n = sqlite3_column_count(st);
    for (int c = 0; c < n; c++) {
        const char *name = sqlite3_column_name(st, c);
        TbnString *key = tbn_str_new(name ? name : "");
        TbnValue v;
        switch (sqlite3_column_type(st, c)) {
        case TBN_SQLITE_INTEGER: v = tbn_val_int((int64_t)sqlite3_column_int64(st, c)); break;
        case TBN_SQLITE_FLOAT: v = tbn_val_double(sqlite3_column_double(st, c)); break;
        case TBN_SQLITE_NULL: v = tbn_val_null(); break;
        default: {
            const unsigned char *txt = sqlite3_column_text(st, c);
            int len = sqlite3_column_bytes(st, c);
            TbnString *s = tbn_str_new_len(txt ? (const char *)txt : "", len > 0 ? (size_t)len : 0);
            v = tbn_val_str(s); /* مرجعنا الوحيد، والقاموس يحتفظ به بعد قليل */
            break;
        }
        }
        tbn_map_set(row, key, v); /* يحتفظ بالمفتاح والقيمة */
        tbn_str_release(key);
        tbn_value_release(v);
    }
    return tbn_val_map(row);
}

/* استعلام يعيد كل الصفوف: قائمة قواميس */
static TBN_UNUSED TbnList *tbn_db_query(int64_t h, TbnString *sql, TbnList *params) {
    TbnList *rows = tbn_list_new();
    sqlite3 *db = tbn_db_at(h);
    if (!db || !sql) return rows;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, sql->data, -1, &st, NULL) != TBN_SQLITE_OK) {
        tbn_db_set_error(sqlite3_errmsg(db));
        if (st) sqlite3_finalize(st);
        return rows;
    }
    if (!tbn_db_bind(st, params)) { sqlite3_finalize(st); return rows; }
    for (;;) {
        int rc = sqlite3_step(st);
        if (rc == TBN_SQLITE_ROW) {
            TbnValue row = tbn_db_row(st);
            tbn_list_push_raw(rows, row);
            tbn_value_release(row);
        } else if (rc == TBN_SQLITE_DONE) {
            break;
        } else {
            tbn_db_set_error(sqlite3_errmsg(db));
            break;
        }
    }
    sqlite3_finalize(st);
    return rows;
}

/* أول صف فقط، أو عدم لو ما في نتيجة */
static TBN_UNUSED TbnValue tbn_db_query_one(int64_t h, TbnString *sql, TbnList *params) {
    sqlite3 *db = tbn_db_at(h);
    if (!db || !sql) return tbn_val_null();
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, sql->data, -1, &st, NULL) != TBN_SQLITE_OK) {
        tbn_db_set_error(sqlite3_errmsg(db));
        if (st) sqlite3_finalize(st);
        return tbn_val_null();
    }
    if (!tbn_db_bind(st, params)) { sqlite3_finalize(st); return tbn_val_null(); }
    TbnValue out = tbn_val_null();
    int rc = sqlite3_step(st);
    if (rc == TBN_SQLITE_ROW) out = tbn_db_row(st);
    else if (rc != TBN_SQLITE_DONE) tbn_db_set_error(sqlite3_errmsg(db));
    sqlite3_finalize(st);
    return out;
}
