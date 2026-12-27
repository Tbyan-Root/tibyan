#ifndef TIBYAN_TOOLS_H
#define TIBYAN_TOOLS_H
/* أدوات المطوّر (البلوك ٢): تنسيق، توثيق، مراقبة، جلسة تفاعلية.
   كلها C11 صافية بلا اعتماديات. */
int tool_fmt(int argc, char **argv);
/* نص منسّق من مصدر في الذاكرة؛ يحرره المستدعي بـfree، أو NULL */
char *tool_fmt_text(const char *src);
int tool_fmt_check_report(const char *path);
int tool_doc(int argc, char **argv);
int tool_watch(int argc, char **argv, const char *self_exe);
int tool_repl(int argc, char **argv, const char *self_exe);
/* حزم: init/add/update/remove/list/search/vendor/check-license/check
   (فحص الحزم دون شبكة) — C11 داخل الثنائي، git عملية فرعية فقط. */
int tool_pkg(const char *cmd, int argc, char **argv, const char *self_exe);
/* اختبار: يكتشف ملفات «*.اختبار.tbn» ويشغّل كل واحد ويجمع النتائج */
int tool_test(int argc, char **argv, const char *self_exe);
#endif
