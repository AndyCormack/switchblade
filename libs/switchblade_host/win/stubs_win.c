// Explicit unavailable stubs for macOS-only DesktopHost entry points that are capability-gated
// out on Windows (Spotlight screenshot search, Storage scanner,
// macOS Open-dialog injection, out-of-process Vision OCR worker, and CGEventTap recorder gate).
#include "switchblade_abi.h"

uint64_t switchblade_mac_ocr_worker(const uint8_t *path, uint64_t path_len, uint64_t join_newline) {
    (void)path; (void)path_len; (void)join_newline;
    return 0u;
}

uint64_t switchblade_mac_screenshots_search(uint64_t host, uint64_t seq, const uint8_t *query, uint64_t query_len) {
    (void)host; (void)seq; (void)query; (void)query_len;
    return 0u;
}

uint64_t switchblade_mac_screenshots_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

uint64_t switchblade_mac_open_dialog_status(uint64_t host) {
    (void)host;
    return 0u;
}

uint64_t switchblade_mac_open_dialog_use(uint64_t host, uint64_t expected_seq, const uint8_t *path, uint64_t path_len) {
    (void)host; (void)expected_seq; (void)path; (void)path_len;
    return 0u;
}

uint64_t switchblade_mac_set_hotkey_recorder(uint64_t host, uint64_t enabled) {
    (void)host; (void)enabled;
    return 0u;
}

uint64_t switchblade_mac_storage_scan(uint64_t host, const uint8_t *path, uint64_t len) {
    (void)host; (void)path; (void)len;
    return 0u;
}

uint64_t switchblade_mac_storage_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

uint64_t switchblade_mac_storage_trash(uint64_t host, const uint8_t *bytes, uint64_t len) {
    (void)host; (void)bytes; (void)len;
    return 0u;
}
