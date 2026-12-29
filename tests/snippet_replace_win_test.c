// Exercise real replacement code with a fake UIA field and an in-memory clipboard.
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <assert.h>
#include <stdint.h>
#include <wchar.h>

static HWND target = (HWND)(uintptr_t)1;
static DWORD sequence = 1;
static HANDLE clip;
static int opens;
static int excluded;

static HANDLE set_data(UINT format, HANDLE data) {
    if (format == CF_UNICODETEXT) clip = data;
    else {
        excluded++;
        GlobalFree(data);
    }
    sequence++;
    return data;
}

static int clear_clip(void) {
    if (clip) GlobalFree(clip);
    clip = NULL;
    sequence++;
    return TRUE;
}

static DWORD owner(HWND window, DWORD *pid) {
    (void)window;
    *pid = 312;
    return 1;
}

#define IsWindow(h) ((h) == target)
#define GetForegroundWindow() target
#define GetWindowThreadProcessId owner
#define GetClassNameW(h,c,n) ((void)(h), (void)(c), (void)(n), 0)
#define CreateWindowExW(...) target
#define DestroyWindow(h) ((void)(h))
#define OpenClipboard(h) ((void)(h), ++opens)
#define CloseClipboard() ((void)0)
#define CountClipboardFormats() (clip != NULL)
#define EnumClipboardFormats(f) ((f) == 0 ? CF_UNICODETEXT : 0)
#define GetClipboardData(f) clip
#define EmptyClipboard clear_clip
#define SetClipboardData set_data
#define RegisterClipboardFormatW(name) 700u
#define GetClipboardSequenceNumber() sequence
#define SendInput(n,inputs,size) ((void)(inputs), abort(), (n))

#include "../libs/switchblade_host/win/snippets_win.c"

uint64_t switchblade_mac_ax_is_trusted(void) { return 1; }
uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b) {
    (void)host; (void)kind; (void)mods; (void)a; (void)b;
    return 0;
}

static const wchar_t *field;
static BSTR replacement;

static HRESULT STDMETHODCALLTYPE set_value(IUIAutomationValuePattern *self, BSTR text) {
    (void)self;
    replacement = SysAllocStringLen(text, SysStringLen(text));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_readonly(IUIAutomationValuePattern *self, BOOL *out) {
    (void)self;
    *out = FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_text(IUIAutomationTextRange *self, int cap, BSTR *out) {
    (void)self;
    size_t n = wcslen(field);
    *out = SysAllocStringLen(field, n > (size_t)cap ? (UINT)cap : (UINT)n);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE release_range(IUIAutomationTextRange *self) { (void)self; return 1; }
static ULONG STDMETHODCALLTYPE release_value(IUIAutomationValuePattern *self) { (void)self; return 1; }

static HRESULT STDMETHODCALLTYPE document(IUIAutomationTextPattern *self, IUIAutomationTextRange **out) {
    (void)self;
    static IUIAutomationTextRangeVtbl methods = { .GetText = get_text, .Release = release_range };
    static IUIAutomationTextRange range = { &methods };
    *out = &range;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE pattern(IUIAutomationElement *self, PATTERNID id, REFIID iid, void **out) {
    (void)self; (void)iid;
    assert(id == SNIP_UIA_VALUEPATTERN_ID);
    static IUIAutomationValuePatternVtbl methods = {
        .SetValue = set_value, .get_CurrentIsReadOnly = get_readonly, .Release = release_value,
    };
    static IUIAutomationValuePattern value = { &methods };
    *out = &value;
    return S_OK;
}

static void direct_replace(void) {
    IUIAutomationElementVtbl element_methods = { .GetCurrentPatternAs = pattern };
    IUIAutomationElement focus = { &element_methods };
    IUIAutomationTextPatternVtbl methods = { .get_DocumentRange = document };
    IUIAutomationTextPattern text = { &methods };
    SnipWorker w = { .pending = { .focus = &focus, .tp = &text, .kw = L";sig", .kw_len = 4,
                                  .pid = 312, .target = target } };
    uint8_t body[] = "first\nsecond";
    SnipApplyReq req = { .text = body, .text_len = sizeof(body) - 1 };
    SetEnvironmentVariableW(L"SWITCHBLADE_SNIPPET_PASTE", NULL);
    field = L";sig continued";
    assert(!snip_replace(&w, &req) && !replacement && !opens);
    field = L"draft ;sig";
    assert(!snip_replace(&w, &req) && !replacement && !opens);
    field = L";sig";
    assert(snip_replace(&w, &req) && !opens);
    assert(SysStringLen(replacement) == 12 && !wcscmp(replacement, L"first\nsecond"));
    SysFreeString(replacement);
}

static void temporary_paste(void) {
    SnipPaste paste = {0};
    clip = snip_copy_bytes(L"original", sizeof(L"original"));
    SetEnvironmentVariableW(L"SWITCHBLADE_SNIPPET_PASTE", L"1");
    assert(snip_paste_enabled());
    assert(snip_begin_paste(&paste, L"one\ntwo"));
    assert(excluded && !wcscmp(GlobalLock(clip), L"one\ntwo"));
    GlobalUnlock(clip);
    snip_end_paste(&paste);
    assert(!wcscmp(GlobalLock(clip), L"original"));
    GlobalUnlock(clip);

    paste = (SnipPaste){0};
    assert(snip_begin_paste(&paste, L"one\ntwo"));
    clear_clip();
    set_data(CF_UNICODETEXT, snip_copy_bytes(L"new", sizeof(L"new")));
    snip_end_paste(&paste);
    assert(!wcscmp(GlobalLock(clip), L"new"));
    GlobalUnlock(clip);
    clear_clip();
}

int main(void) {
    direct_replace();
    temporary_paste();
    return 0;
}
