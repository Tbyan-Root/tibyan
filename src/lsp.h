#ifndef TIBYAN_LSP_H
#define TIBYAN_LSP_H

/* خادم اللغة: JSON-RPC 2.0 على stdin/stdout بترويسة Content-Length،
   يستخدم المحلل والمدقق والمنسّق نفسها داخل العملية (بلا عملية فرعية).
   كل تشخيص أو تتبع على stderr، ولا شيء على stdout غير رسائل البروتوكول. */
int lsp_run(void);

#endif
