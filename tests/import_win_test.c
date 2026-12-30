#include <assert.h>
#include <stdio.h>
#include "../libs/switchblade_host/win/import_win.c"

void *ui_win_hwnd_for_host(uint64_t host) {
    (void)host;
    return NULL;
}

static void test_export(void) {
    wchar_t temp[MAX_PATH], name[MAX_PATH], path[MAX_PATH];
    DWORD length = GetTempPathW(ARRAYSIZE(temp), temp);
    assert(length && length < MAX_PATH - 20);
    assert(GetTempFileNameW(temp, L"sbi", 0, name));
    assert(swprintf_s(path, ARRAYSIZE(path), L"%ls.JsOn", name) > 0);
    assert(MoveFileW(name, path));

    uint8_t buf[256];
    assert(import_read(path, buf, sizeof(buf)) == -1);
    const char json[] = "[{\"name\":\"Greeting\",\"keyword\":\";hi\",\"text\":\"Hello\"}]";
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(file != INVALID_HANDLE_VALUE);
    DWORD written;
    assert(WriteFile(file, json, sizeof(json) - 1, &written, NULL) && written == sizeof(json) - 1);
    assert(CloseHandle(file));

    size_t frame = LAUNCHER_IMPORT_PREFIX_BYTES + written;
    assert(import_read(path, buf, frame - 1) == -1);
    assert(import_read(path, buf, frame) == (int64_t)frame);
    assert(memcmp(buf, "J\n", 2) == 0 && memcmp(buf + 2, json, written) == 0);

    wchar_t backup[MAX_PATH];
    assert(swprintf_s(backup, ARRAYSIZE(backup), L"%ls.RayConfig", name) > 0);
    assert(MoveFileW(path, backup));
    assert(import_read(backup, buf, frame) == (int64_t)frame);
    assert(memcmp(buf, "R\n", 2) == 0 && memcmp(buf + 2, json, written) == 0);
    assert(MoveFileW(backup, path));

    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(file != INVALID_HANDLE_VALUE);
    assert(SetFilePointer(file, LAUNCHER_IMPORT_MAX_OUT_BYTES + 1, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER);
    assert(SetEndOfFile(file));
    assert(CloseHandle(file));
    assert(import_read(path, buf, sizeof(buf)) == -1);
    assert(DeleteFileW(path));
}

int main(void) {
    uint8_t buf[16] = {0};
    assert(switchblade_mac_pick_import(1, buf, sizeof(buf)) == 0);
    assert(switchblade_mac_import_review(1, (const uint8_t *)"Add", 3, 1, 0, 1) == 0);
    assert(import_review_text((const uint8_t *)"A\0B", 3) == NULL);
    assert(import_review_text((const uint8_t *)"\xff", 1) == NULL);

    const char review[] = "Add   Caf\xc3\xa9\nHello\n\nSkip\r\nDuplicate";
    wchar_t *text = import_review_text((const uint8_t *)review, strlen(review));
    assert(text && wcscmp(text, L"Add   Caf\u00e9\r\nHello\r\n\r\nSkip\r\nDuplicate") == 0);
    free(text);

    test_export();
    puts("Windows import tests passed");
    return 0;
}
