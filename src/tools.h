#ifndef TIBYAN_TOOLS_H
#define TIBYAN_TOOLS_H
/* أدوات المطوّر (البلوك ٢): تنسيق، توثيق، مراقبة، جلسة تفاعلية.
   كلها C11 صافية بلا اعتماديات. */
int tool_fmt(int argc, char **argv);
int tool_doc(int argc, char **argv);
int tool_watch(int argc, char **argv, const char *self_exe);
int tool_repl(int argc, char **argv, const char *self_exe);
#endif
