/* Syntax-check stub only: lets gcc parse browser (emscripten) sources. */
#ifndef CP_WEB_EMSCRIPTEN_STUB_H
#define CP_WEB_EMSCRIPTEN_STUB_H
#define EMSCRIPTEN_KEEPALIVE __attribute__((used))
#define EM_JS(ret, name, params, ...) ret name params
double emscripten_get_now(void);
#endif
