#include "WindUIShim.h"

#include <dlfcn.h>

#include "WindUI.h"

namespace {

struct Api {
    int (*isReady)() = nullptr;
    int (*nextId)() = nullptr;
    int (*command)(const char*, const char*, int) = nullptr;
    void (*on)(int, WindUI_Callback, void*) = nullptr;
    void (*off)(int) = nullptr;
    void (*setOverlaySize)(int, int) = nullptr;
    void (*setOpenButtonEnabled)(int) = nullptr;
    void (*open)() = nullptr;
    void (*close)() = nullptr;
    void (*setUIScale)(double) = nullptr;
    double (*getUIScale)() = nullptr;
    void (*setTransparency)(double) = nullptr;
    double (*getTransparency)() = nullptr;
    void (*getWindowSize)(int*, int*) = nullptr;
    const char* (*getLockedIds)(int) = nullptr;
    const char* (*getCurrentTheme)() = nullptr;
    const char* (*getThemes)() = nullptr;
    void (*setTheme)(const char*) = nullptr;
    void (*onKeyValidation)(int, WindUI_KeyValidator, void*) = nullptr;
};

Api g;

void* gHandle = nullptr;

template <class F>
void load(F& slot, const char* name) {
    void* sym = dlsym(RTLD_DEFAULT, name);
    if (!sym && gHandle) sym = dlsym(gHandle, name);
    slot = reinterpret_cast<F>(sym);
}

}  // namespace

namespace blockfinder {

bool bindWindUi() {
    if (!gHandle) gHandle = dlopen("libWindUI.so", RTLD_NOW | RTLD_NOLOAD);
    load(g.isReady, "WindUI_IsReady");
    load(g.nextId, "WindUI_NextId");
    load(g.command, "WindUI_Command");
    load(g.on, "WindUI_On");
    load(g.off, "WindUI_Off");
    load(g.setOverlaySize, "WindUI_SetOverlaySize");
    load(g.setOpenButtonEnabled, "WindUI_SetOpenButtonEnabled");
    load(g.open, "WindUI_Open");
    load(g.close, "WindUI_Close");
    load(g.setUIScale, "WindUI_SetUIScale");
    load(g.getUIScale, "WindUI_GetUIScale");
    load(g.setTransparency, "WindUI_SetTransparency");
    load(g.getTransparency, "WindUI_GetTransparency");
    load(g.getWindowSize, "WindUI_GetWindowSize");
    load(g.getLockedIds, "WindUI_GetLockedIdsJSON");
    load(g.getCurrentTheme, "WindUI_GetCurrentTheme");
    load(g.getThemes, "WindUI_GetThemesJSON");
    load(g.setTheme, "WindUI_SetTheme");
    load(g.onKeyValidation, "WindUI_OnKeyValidation");
    return g.nextId && g.command && g.on && g.off;
}

}  // namespace blockfinder

extern "C" {

int WindUI_IsReady(void) { return g.isReady ? g.isReady() : 0; }
int WindUI_NextId(void) { return g.nextId ? g.nextId() : 0; }
int WindUI_Command(const char* method, const char* payload, int persistent) {
    return g.command ? g.command(method, payload, persistent) : 0;
}
void WindUI_On(int id, WindUI_Callback cb, void* userdata) {
    if (g.on) g.on(id, cb, userdata);
}
void WindUI_Off(int id) {
    if (g.off) g.off(id);
}
void WindUI_SetOverlaySize(int w, int h) {
    if (g.setOverlaySize) g.setOverlaySize(w, h);
}
void WindUI_SetOpenButtonEnabled(int enabled) {
    if (g.setOpenButtonEnabled) g.setOpenButtonEnabled(enabled);
}
void WindUI_Open(void) {
    if (g.open) g.open();
}
void WindUI_Close(void) {
    if (g.close) g.close();
}
void WindUI_SetUIScale(double v) {
    if (g.setUIScale) g.setUIScale(v);
}
double WindUI_GetUIScale(void) { return g.getUIScale ? g.getUIScale() : 1.0; }
void WindUI_SetTransparency(double v) {
    if (g.setTransparency) g.setTransparency(v);
}
double WindUI_GetTransparency(void) { return g.getTransparency ? g.getTransparency() : 0.0; }
void WindUI_GetWindowSize(int* w, int* h) {
    if (g.getWindowSize) g.getWindowSize(w, h);
}
const char* WindUI_GetLockedIdsJSON(int locked) { return g.getLockedIds ? g.getLockedIds(locked) : "[]"; }
const char* WindUI_GetCurrentTheme(void) { return g.getCurrentTheme ? g.getCurrentTheme() : "Dark"; }
const char* WindUI_GetThemesJSON(void) { return g.getThemes ? g.getThemes() : "[]"; }
void WindUI_SetTheme(const char* name) {
    if (g.setTheme) g.setTheme(name);
}
void WindUI_OnKeyValidation(int id, WindUI_KeyValidator cb, void* userdata) {
    if (g.onKeyValidation) g.onKeyValidation(id, cb, userdata);
}

}
