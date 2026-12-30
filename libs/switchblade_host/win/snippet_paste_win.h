// Optional temporary paste. Never discard
// clipboard formats we cannot reconstruct, or overwrite a newer copy.
#pragma once

typedef struct {
    UINT format;
    HGLOBAL data;
} SnipFormat;

typedef struct {
    HWND owner;
    DWORD sequence;
    SnipFormat saved[12];
    unsigned count;
} SnipPaste;

static bool snip_paste_enabled(bool no_enter) {
    wchar_t flag[4];
    DWORD n = GetEnvironmentVariableW(L"SWITCHBLADE_SNIPPET_PASTE", flag, ARRAYSIZE(flag));
    return (no_enter && n == 1 && flag[0] == L'1') || (n == 3 && !wcscmp(flag, L"all"));
}

static HGLOBAL snip_copy_bytes(const void *data, SIZE_T size) {
    HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!copy) return NULL;
    void *dest = GlobalLock(copy);
    if (!dest) {
        GlobalFree(copy);
        return NULL;
    }
    memcpy(dest, data, size);
    GlobalUnlock(copy);
    return copy;
}

static bool snip_save_formats(SnipPaste *paste) {
    int count = CountClipboardFormats();
    if (count < 0 || count > (int)ARRAYSIZE(paste->saved)) return false;
    UINT fmt = 0;
    SIZE_T left = 8u * 1024u * 1024u;
    for (int i = 0; i < count; i++) {
        fmt = EnumClipboardFormats(fmt);
        if (!fmt || (fmt != CF_TEXT && fmt != CF_OEMTEXT && fmt != CF_UNICODETEXT && fmt != CF_LOCALE &&
                     fmt != RegisterClipboardFormatW(L"HTML Format") &&
                     fmt != RegisterClipboardFormatW(L"Rich Text Format"))) return false;
        HANDLE data = GetClipboardData(fmt);
        SIZE_T size = data ? GlobalSize(data) : 0;
        if (!size || size > left) return false;
        void *src = GlobalLock(data);
        if (!src) return false;
        HGLOBAL copy = snip_copy_bytes(src, size);
        GlobalUnlock(data);
        if (!copy) return false;
        paste->saved[paste->count++] = (SnipFormat){ fmt, copy };
        left -= size;
    }
    return true;
}

extern void switchblade_win_clip_restored(DWORD seq);

static void snip_restore_locked(SnipPaste *paste) {
    if (!EmptyClipboard()) return;
    for (unsigned i = 0; i < paste->count; i++) {
        SnipFormat *item = &paste->saved[i];
        if (SetClipboardData(item->format, item->data)) item->data = NULL;
    }
    switchblade_win_clip_restored(GetClipboardSequenceNumber());
}

static void snip_end_paste(SnipPaste *paste) {
    if (paste->sequence) {
        for (int i = 0; i < 40; i++) {
            if (OpenClipboard(paste->owner)) {
                if (GetClipboardSequenceNumber() == paste->sequence) snip_restore_locked(paste);
                CloseClipboard();
                break;
            }
            Sleep(10);
        }
    }
    for (unsigned i = 0; i < paste->count; i++) {
        if (paste->saved[i].data) GlobalFree(paste->saved[i].data);
    }
    if (paste->owner) DestroyWindow(paste->owner);
}

static bool snip_begin_paste(SnipPaste *paste, const wchar_t *text) {
    paste->owner = CreateWindowExW(0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    if (!paste->owner || !OpenClipboard(paste->owner)) return false;
    if (!snip_save_formats(paste)) {
        CloseClipboard();
        return false;
    }

    UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    DWORD zero = 0;
    HGLOBAL marker = snip_copy_bytes(&zero, sizeof(zero));
    HGLOBAL content = snip_copy_bytes(text, (wcslen(text) + 1) * sizeof(wchar_t));
    if (marker && content && exclude && EmptyClipboard()) {
        if (SetClipboardData(exclude, marker)) {
            marker = NULL;
            if (SetClipboardData(CF_UNICODETEXT, content)) {
                content = NULL;
                paste->sequence = GetClipboardSequenceNumber();
            }
        }
        if (!paste->sequence) snip_restore_locked(paste);
    }
    CloseClipboard();
    if (marker) GlobalFree(marker);
    if (content) GlobalFree(content);
    return paste->sequence != 0;
}
