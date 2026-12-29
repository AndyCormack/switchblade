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
// the text, including after the caret. Never read the full editor contents.
static bool snip_set_keyword_value(SnipWorker *w, BSTR text) {
    SnipPendingCom *p = &w->pending;
    IUIAutomationValuePattern *value = NULL;
    if (FAILED(IUIAutomationElement_GetCurrentPatternAs(
            p->focus, SNIP_UIA_VALUEPATTERN_ID, &IID_IUIAutomationValuePattern, (void **)&value)) || !value) return false;

    BOOL readonly = TRUE;
    IUIAutomationTextRange *doc = NULL;
    BSTR contents = NULL;
    bool applied = SUCCEEDED(IUIAutomationValuePattern_get_CurrentIsReadOnly(value, &readonly)) && !readonly &&
        SUCCEEDED(IUIAutomationTextPattern_get_DocumentRange(p->tp, &doc)) && doc &&
        SUCCEEDED(IUIAutomationTextRange_GetText(doc, (int)p->kw_len + 1, &contents)) &&
        snip_exact_keyword(contents, SysStringLen(contents), p->kw, p->kw_len) &&
        snip_still_target(p->pid, p->target) &&
        IUIAutomationValuePattern_SetValue(value, text) == S_OK;
    SysFreeString(contents);
    if (doc) IUIAutomationTextRange_Release(doc);
    IUIAutomationValuePattern_Release(value);
    return applied;
}

static bool snip_paste_keyword(SnipWorker *w, const wchar_t *text) {
    SnipPendingCom *p = &w->pending;
    SnipPaste paste = {0};
    bool sent = false;
    if (snip_begin_paste(&paste, text) && snip_current_target(w) &&
        snip_release_modifiers(p->pid, p->target) && snip_select_keyword(p->tp, p->kw, p->kw_len) &&
        snip_still_target(p->pid, p->target) && GetClipboardSequenceNumber() == paste.sequence) {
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

static bool snip_replace(SnipWorker *w, const SnipApplyReq *req) {
    SnipPendingCom *p = &w->pending;
    bool line_break = req->text_len && (memchr(req->text, '\n', req->text_len) ||
                                       memchr(req->text, '\r', req->text_len));
    if (line_break && !p->return_safe) {
        int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)req->text,
                                      (int)req->text_len, NULL, 0);
        if (!len) return false;
        BSTR wide = SysAllocStringLen(NULL, (UINT)len);
        if (!wide) return false;
        bool ok = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)req->text,
                                      (int)req->text_len, wide, len) == len &&
                  (snip_set_keyword_value(w, wide) || (snip_paste_enabled() && snip_paste_keyword(w, wide)));
        SysFreeString(wide);
        return ok;
    }

    if (!snip_release_modifiers(p->pid, p->target) || !snip_select_keyword(p->tp, p->kw, p->kw_len)) return false;
    return req->text_len ? snip_type_utf8(req->text, req->text_len, p->pid, p->target)
                         : snip_delete_selection(p->pid, p->target);
}
