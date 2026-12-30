#include "switchblade_abi.h"
#include "launcher_import.h"
#include <windows.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <wchar.h>

extern void *ui_win_hwnd_for_host(uint64_t host);

static HWND import_owner(uint64_t host) {
    wchar_t headless[16];
    DWORD n = GetEnvironmentVariableW(L"SWITCHBLADE_HEADLESS", headless, ARRAYSIZE(headless));
    if (!host || n >= ARRAYSIZE(headless) || (n && wcscmp(headless, L"0"))) return NULL;

    HWND owner = ui_win_hwnd_for_host(host);
    if (!owner || !IsWindowVisible(owner) || !IsWindowEnabled(owner)) return NULL;
    return GetWindowThreadProcessId(owner, NULL) == GetCurrentThreadId() ? owner : NULL;
}

static int64_t import_read(const wchar_t *path, uint8_t *buf, uint64_t cap) {
    if (!path || !buf || cap <= LAUNCHER_IMPORT_PREFIX_BYTES) return -1;
    const wchar_t *ext = wcsrchr(path, L'.');
    if (!ext) return -1;

    uint8_t tag;
    DWORD limit = LAUNCHER_IMPORT_MAX_TEXT_BYTES;
    if (!_wcsicmp(ext, L".json")) {
        tag = 'J';
        limit = LAUNCHER_IMPORT_MAX_OUT_BYTES;
    } else if (!_wcsicmp(ext, L".rayconfig")) {
        tag = 'R';
        limit = LAUNCHER_IMPORT_MAX_INPUT_BYTES;
    } else if (!_wcsicmp(ext, L".alfredsnippets") || !_wcsicmp(ext, L".zip")) {
        tag = 'A';
        limit = LAUNCHER_IMPORT_MAX_INPUT_BYTES;
    } else if (!_wcsicmp(ext, L".csv")) {
        tag = 'C';
    } else if (!_wcsicmp(ext, L".tsv")) {
        tag = 'V';
    } else if (!_wcsicmp(ext, L".yaml") || !_wcsicmp(ext, L".yml") ||
               !_wcsicmp(ext, L".plist") || !_wcsicmp(ext, L".textexpander")) {
        tag = 'T';
    } else {
        return -1;
    }

    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) return -1;

    BY_HANDLE_FILE_INFORMATION info;
    DWORD count = 0;
    bool ok = GetFileType(file) == FILE_TYPE_DISK && GetFileInformationByHandle(file, &info)
        && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        && !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow <= limit
        && info.nFileSizeLow <= cap - LAUNCHER_IMPORT_PREFIX_BYTES
        && ReadFile(file, buf + LAUNCHER_IMPORT_PREFIX_BYTES, info.nFileSizeLow, &count, NULL)
        && count == info.nFileSizeLow;
    CloseHandle(file);
    if (!ok) return -1;

    buf[0] = tag;
    buf[1] = '\n';
    return count + LAUNCHER_IMPORT_PREFIX_BYTES;
}

int64_t switchblade_mac_pick_import(uint64_t host, uint8_t *buf, uint64_t cap) {
    HWND owner = import_owner(host);
    if (!owner) return 0;

    wchar_t path[32768] = {0};
    OPENFILENAMEW picker = {
        .lStructSize = sizeof(picker), .hwndOwner = owner,
        .lpstrFile = path, .nMaxFile = ARRAYSIZE(path), .lpstrTitle = L"Import",
        .lpstrFilter = L"Supported exports\0*.json;*.rayconfig;*.alfredsnippets;*.zip;*.csv;*.tsv;*.yml;*.yaml;*.plist;*.textexpander\0"
                       L"Raycast exports\0*.json;*.rayconfig\0Alfred snippets\0*.alfredsnippets;*.zip\0",
        .Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY |
                 OFN_DONTADDTORECENT | OFN_NODEREFERENCELINKS | OFN_EXPLORER,
    };
    if (!GetOpenFileNameW(&picker)) return CommDlgExtendedError() ? -1 : 0;
    return import_read(path, buf, cap);
}

typedef struct {
    const wchar_t *text;
    uint64_t ready, skipped, expanding;
} ImportReview;

static HWND import_control(HWND dialog, const wchar_t *kind, const wchar_t *label, DWORD style,
                           int id, int x, int y, int width, int height) {
    RECT rect = { x, y, x + width, y + height };
    if (!MapDialogRect(dialog, &rect)) return NULL;

    HWND control = CreateWindowExW(0, kind, label, WS_CHILD | WS_VISIBLE | style, rect.left, rect.top,
                                   rect.right - rect.left, rect.bottom - rect.top, dialog,
                                   (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    if (control) SendMessageW(control, WM_SETFONT, SendMessageW(dialog, WM_GETFONT, 0, 0), FALSE);
    return control;
}

static INT_PTR CALLBACK import_dialog(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        const ImportReview *review = (const ImportReview *)lp;
        SetWindowTextW(dialog, review->ready ? L"Review Import" : L"Nothing to Import");
        wchar_t summary[180];
        swprintf_s(summary, ARRAYSIZE(summary), L"%llu ready   \u00b7   %llu skipped%ls",
                   review->ready, review->skipped,
                   review->ready && review->expanding ? L"\r\nAuto-Expand Snippets is on." : L"");

        HWND counts = import_control(dialog, L"STATIC", summary, SS_LEFT, -1, 10, 8, 320, 24);
        HWND items = import_control(dialog, L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER |
                                    ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 100, 10, 34, 320, 154);
        HWND cancel = import_control(dialog, L"BUTTON", review->ready ? L"Cancel" : L"Done",
                                     WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL, 264, 196, 66, 16);
        HWND apply = review->ready ? import_control(dialog, L"BUTTON", L"Import", WS_TABSTOP | BS_PUSHBUTTON,
                                                    IDOK, 192, 196, 66, 16) : NULL;
        if (!counts || !items || !cancel || (review->ready && !apply) || !SetWindowTextW(items, review->text)
            || (size_t)GetWindowTextLengthW(items) != wcslen(review->text)) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }

        SendMessageW(dialog, DM_SETDEFID, IDCANCEL, 0);
        SetFocus(cancel);
        return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDCANCEL || LOWORD(wp) == IDOK)) {
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

static wchar_t *import_review_text(const uint8_t *text, uint64_t len) {
    if (!text || !len || len > INT_MAX || memchr(text, 0, len)) return NULL;
    int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)text, (int)len, NULL, 0);
    if (chars <= 0) return NULL;

    // The standard multiline Edit control expects CRLF. Convert in place from the back.
    wchar_t *wide = calloc(2u * (size_t)chars + 1u, sizeof(*wide));
    if (!wide) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)text, (int)len, wide, chars) != chars) {
        free(wide);
        return NULL;
    }
    size_t end = (size_t)chars;
    for (int i = 0; i < chars; i++) {
        if (wide[i] == L'\n' && (!i || wide[i - 1] != L'\r')) end++;
    }
    for (int i = chars - 1; i >= 0; i--) {
        wide[--end] = wide[i];
        if (wide[i] == L'\n' && (!i || wide[i - 1] != L'\r')) wide[--end] = L'\r';
    }
    return wide;
}

uint64_t switchblade_mac_import_review(uint64_t host, const uint8_t *text, uint64_t len,
                                       uint64_t ready, uint64_t skipped, uint64_t expanding) {
    HWND owner = import_owner(host);
    if (!owner) return 0;
    wchar_t *wide = import_review_text(text, len);
    if (!wide) return 0;

    alignas(4) const struct {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title, point_size;
        wchar_t font[9];
    } layout = {
        .dialog = { .style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT,
                    .cx = 340, .cy = 222 },
        .point_size = 9, .font = L"Segoe UI",
    };
    ImportReview review = { wide, ready, skipped, expanding };
    INT_PTR choice = DialogBoxIndirectParamW(GetModuleHandleW(NULL), &layout.dialog, owner,
                                             import_dialog, (LPARAM)&review);
    free(wide);
    return ready && choice == IDOK;
}
