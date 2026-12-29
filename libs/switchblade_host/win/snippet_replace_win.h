#pragma once

#include "snippet_paste_win.h"

static bool snip_current_target(SnipWorker *w) {
    SnipPendingCom *p = &w->pending;
    if (snip_candidate_stale(p->at_ms, p->pid, p->target)) return false;
    bool return_safe = false;
    IUIAutomationElement *current = snip_focused_editor(w, p->pid, &return_safe);
    if (!current) return false;
    BOOL same = FALSE;
    HRESULT hr = IUIAutomation_CompareElements(w->uia, p->focus, current, &same);
    IUIAutomationElement_Release(current);
    return SUCCEEDED(hr) && same && p->return_safe == return_safe;
}

// SetValue replaces the entire field. Only use it when the keyword is all
// the text, including after the caret. Only search fields can lack a range.
typedef enum { SNIP_UNAVAILABLE, SNIP_APPLIED, SNIP_UNCERTAIN } SnipEdit;

static SnipEdit snip_set_keyword_value(SnipWorker *w, BSTR text) {
    SnipPendingCom *p = &w->pending;
    IUIAutomationValuePattern *value = NULL;
    if (FAILED(IUIAutomationElement_GetCurrentPatternAs(
            p->focus, SNIP_UIA_VALUEPATTERN_ID, &IID_IUIAutomationValuePattern, (void **)&value)) || !value) return SNIP_UNAVAILABLE;

    BOOL readonly = TRUE;
    IUIAutomationTextRange *doc = NULL;
    BSTR contents = NULL;
    HRESULT hr = E_FAIL;
    if (SUCCEEDED(IUIAutomationValuePattern_get_CurrentIsReadOnly(value, &readonly)) && !readonly) {
        if (!p->tp) hr = IUIAutomationValuePattern_get_CurrentValue(value, &contents);
        else if (SUCCEEDED(IUIAutomationTextPattern_get_DocumentRange(p->tp, &doc)) && doc)
            hr = IUIAutomationTextRange_GetText(doc, (int)p->kw_len + 1, &contents);
    }
    SnipEdit result = SNIP_UNAVAILABLE;
    if (SUCCEEDED(hr) &&
        snip_exact_keyword(contents, SysStringLen(contents), p->kw, p->kw_len) &&
        snip_still_target(p->pid, p->target)) {
        hr = IUIAutomationValuePattern_SetValue(value, text);
        if (hr == S_OK) result = SNIP_APPLIED;
        else if (hr != E_NOTIMPL && hr != (HRESULT)UIA_E_NOTSUPPORTED && hr != S_FALSE) result = SNIP_UNCERTAIN;
    }
    SysFreeString(contents);
    if (doc) IUIAutomationTextRange_Release(doc);
    IUIAutomationValuePattern_Release(value);
    return result;
}

static bool snip_paste_keyword(SnipWorker *w, const wchar_t *text, bool *available) {
    SnipPendingCom *p = &w->pending;
    SnipPaste paste = {0};
    bool sent = false;
    *available = snip_begin_paste(&paste, text);
    if (*available && snip_still_target(p->pid, p->target) && GetClipboardSequenceNumber() == paste.sequence) {
        INPUT in[4];
        snip_input_key(&in[0], VK_CONTROL, false, false);
        snip_input_key(&in[1], 'V', false, false);
        snip_input_key(&in[2], 'V', true, false);
        snip_input_key(&in[3], VK_CONTROL, true, false);
        sent = snip_send_input(in, 4);
        if (sent) snip_worker_sleep(250u);
    }
    snip_end_paste(&paste);
    return sent;
}

static HWND snip_native_edit(SnipPendingCom *p) {
    UIA_HWND handle = 0;
    if (FAILED(IUIAutomationElement_get_CurrentNativeWindowHandle(p->focus, &handle)) || !handle) return NULL;
    HWND edit = (HWND)(INT_PTR)handle;
    wchar_t name[48];
    if (!IsWindowUnicode(edit) || !GetClassNameW(edit, name, ARRAYSIZE(name)) ||
        (_wcsicmp(name, L"Edit") && _wcsicmp(name, L"RichEdit20W") &&
         _wcsicmp(name, L"RichEdit50W") && _wcsicmp(name, L"RichEditD2DPT"))) return NULL;
    DWORD edit_pid = 0;
    DWORD thread = GetWindowThreadProcessId(edit, &edit_pid);
    GUITHREADINFO gui = { .cbSize = sizeof(gui) };
    if (edit_pid != p->pid || !GetGUIThreadInfo(thread, &gui) || gui.hwndFocus != edit ||
        (GetWindowLongW(edit, GWL_STYLE) & (ES_PASSWORD | ES_READONLY))) return NULL;
    return edit;
}

static bool snip_replace_selection(HWND edit, uint32_t keyword_len, const wchar_t *text) {
    DWORD start = 0, end = 0;
    DWORD_PTR result = 0;
    UINT flags = SMTO_ABORTIFHUNG | SMTO_BLOCK;
    if (!SendMessageTimeoutW(edit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end, flags, SNIP_UIA_TIMEOUT_MS, &result) ||
        end < start || end - start != keyword_len) return false;
    // Never retry a timed-out edit with keystrokes. It may have been applied.
    wchar_t *lines = NULL;
    if (wcspbrk(text, L"\r\n")) {
        lines = malloc((2 * wcslen(text) + 1) * sizeof(wchar_t));
        if (!lines) return false;
        wchar_t *out = lines;
        for (const wchar_t *s = text; *s; s++) {
            if (*s == L'\r' || *s == L'\n') {
                if (*s == L'\r' && s[1] == L'\n') s++;
                *out++ = L'\r';
                *out++ = L'\n';
            } else *out++ = *s;
        }
        *out = 0;
    }
    bool sent = SendMessageTimeoutW(edit, EM_REPLACESEL, TRUE, (LPARAM)(lines ? lines : text),
                                    flags, SNIP_UIA_TIMEOUT_MS, &result) != 0;
    free(lines);
    return sent;
}

static bool snip_insert(SnipWorker *w, BSTR text, bool line_break, bool cursor) {
    SnipPendingCom *p = &w->pending;
    if (!p->tp) return text && !line_break && !cursor && snip_set_keyword_value(w, text) == SNIP_APPLIED;
    HWND edit = text ? snip_native_edit(p) : NULL;
    if (edit && (!line_break || (GetWindowLongW(edit, GWL_STYLE) & ES_MULTILINE))) {
        return snip_select_keyword(p->tp, p->kw, p->kw_len) &&
            snip_still_target(p->pid, p->target) && snip_native_edit(p) == edit &&
            snip_replace_selection(edit, p->kw_len, text);
    }
    bool no_enter = line_break && !p->return_safe;
    if (text && (!cursor || no_enter)) {
        SnipEdit direct = snip_set_keyword_value(w, text);
        if (direct != SNIP_UNAVAILABLE) return direct == SNIP_APPLIED;
    }
    bool paste = text && snip_paste_enabled(no_enter);
    if (no_enter && !paste) return false;
    if (!snip_current_target(w) || !snip_release_modifiers(p->pid, p->target) ||
        !snip_select_keyword(p->tp, p->kw, p->kw_len) || !snip_still_target(p->pid, p->target)) return false;
    if (paste) {
        bool available = false;
        bool sent = snip_paste_keyword(w, text, &available);
        if (available) return sent;
    }
    if (no_enter) return false;
    if (!text) return snip_delete_selection(p->pid, p->target);
    return snip_type_utf16(text, SysStringLen(text), p->pid, p->target);
}

static bool snip_replace(SnipWorker *w, const SnipApplyReq *req) {
    if (!req->text_len) return snip_insert(w, NULL, false, true);
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)req->text, (int)req->text_len, NULL, 0);
    if (!len) return false;
    BSTR wide = SysAllocStringLen(NULL, (UINT)len);
    if (!wide) return false;
    bool ok = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)req->text,
                                  (int)req->text_len, wide, len) == len &&
              snip_insert(w, wide, wcspbrk(wide, L"\r\n") != NULL, req->cursor_back != 0);
    SysFreeString(wide);
    return ok;
}
