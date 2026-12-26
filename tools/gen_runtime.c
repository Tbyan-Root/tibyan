#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    const char *in_path = argc > 1 ? argv[1] : "src/runtime_template.c";
    const char *out_path = argc > 2 ? argv[2] : "src/runtime_text.h";
    FILE *in = fopen(in_path, "rb");
    if (!in) { fprintf(stderr, "gen_runtime: cannot open %s\n", in_path); return 1; }
    if (fseek(in, 0, SEEK_END) != 0) { fprintf(stderr, "gen_runtime: seek failed\n"); fclose(in); return 1; }
    long size = ftell(in);
    if (size < 0) { fprintf(stderr, "gen_runtime: ftell failed\n"); fclose(in); return 1; }
    if (fseek(in, 0, SEEK_SET) != 0) { fprintf(stderr, "gen_runtime: seek failed\n"); fclose(in); return 1; }
    char *buf = malloc((size_t)size + 1);
    if (!buf) { fprintf(stderr, "gen_runtime: out of memory\n"); fclose(in); return 1; }
    if (size > 0 && fread(buf, 1, (size_t)size, in) != (size_t)size) {
        fprintf(stderr, "gen_runtime: read failed\n"); free(buf); fclose(in); return 1;
    }
    fclose(in);
    FILE *out = fopen(out_path, "wb");
    if (!out) { fprintf(stderr, "gen_runtime: cannot open %s\n", out_path); free(buf); return 1; }
    int ok = 1;
    /* اسم المتغير: RUNTIME افتراضيًا، أو الوسيط الثالث (مثال RUNTIME_SQLITE)
       حتى لا يتعارض أكثر من ملف مولّد في نفس الوحدة */
    const char *var = argc > 3 ? argv[3] : "RUNTIME";
    char header[256];
    snprintf(header, sizeof header,
             "/* Generated from %s by tools/gen_runtime.c - do not edit */\n", in_path);
    ok &= fputs(header, out) >= 0;
    snprintf(header, sizeof header, "static const char *%s =\n", var);
    ok &= fputs(header, out) >= 0;
    long i = 0;
    while (i < size) {
        ok &= fputc('"', out) != EOF;
        while (i < size && buf[i] != '\n') {
            char c = buf[i++];
            if (c == '\\') ok &= fputs("\\\\", out) >= 0;
            else if (c == '"') ok &= fputs("\\\"", out) >= 0;
            else ok &= fputc(c, out) != EOF;
        }
        if (i < size && buf[i] == '\n') { ok &= fputs("\\n", out) >= 0; i++; }
        ok &= fputs("\"\n", out) >= 0;
    }
    ok &= fputs(";\n", out) >= 0;
    if (fclose(out) != 0) ok = 0;
    free(buf);
    if (!ok) { fprintf(stderr, "gen_runtime: write failed\n"); return 1; }
    return 0;
}
