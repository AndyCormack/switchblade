// Text whose size animates keeps the glyphs it was first drawn with (libs/ui/win/text_win.c).
#undef NDEBUG
#include "../libs/ui/win/ui_win.h"
#include "../libs/ui/win/compat/ui_clips.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t k_text[] = "\xE2\x98\x85"; // U+2605
static GlyphInst g_out[16];

// Shapes one centered glyph and returns whether anything was drawn into the atlas.
static bool draw(UiText *t, float pt, float scale, float x) {
    ClipRect clips[8] = { { .rect = { 0.0f, 0.0f, 750.0f, 460.0f } } };
    uint32_t clip_count = 1u, clip_ix = 0u;
    TextRun run = {
        .rect = { x, 100.0f, 61.0f, 61.0f },
        .byte_len = sizeof(k_text) - 1u,
        .size_milli = (uint16_t)(pt * 16.0f),
        .align = 1u | UI_RUN_CLIP_INDEX | UI_RUN_BANDED,
        .rgba = { 255u, 255u, 255u, 255u },
    };
    float lanes[4] = { 0.0f, 0.0f, scale, 0.0f };
    memcpy(&lanes[0], &clip_ix, sizeof(clip_ix));
    memcpy(&run.clip, lanes, sizeof(lanes));
    uint32_t n = ui_text_shape(t, &run, 1u, k_text, sizeof(k_text) - 1u, false, g_out, 0u, 16u, clips, &clip_count, 8u, 1u);
    assert(n == 1u);
    uint32_t y0 = 0u, y1 = 0u;
    return ui_text_take_dirty(t, &y0, &y1);
}

int main(void) {
    UiText *t = ui_text_create(2.0f);
    assert(t);
    uint32_t y0 = 0u, y1 = 0u;
    (void)ui_text_take_dirty(t, &y0, &y1);

    assert(draw(t, 30.0f, 0.8f, 100.0f));
    float center = -1.0f;
    for (uint32_t i = 0u; i < 60u; i++) {
        // A drifting x crosses every subpixel position.
        assert(!draw(t, 30.0f, 0.8f + 0.2f * (float)i / 60.0f, 100.0f + 0.13f * (float)i));
    }
    for (uint32_t i = 0u; i < 60u; i++) {
        float scale = 0.8f + 0.2f * (float)i / 60.0f;
        assert(!draw(t, 30.0f, scale, 100.0f));
        // The glyph grows about a fixed center instead of stepping between pixels.
        blood_f32x2 pos = g_out[0].pos;
        uint16_t w_bits = 0u;
        memcpy(&w_bits, &g_out[0].size, sizeof(w_bits));
        float w = ui_f16_bits_to_f32(w_bits);
        float mid = pos[0] + w * 0.5f;
        if (center >= 0.0f) assert(mid - center < 0.2f && center - mid < 0.2f);
        center = mid;
    }

    // Changing the point size instead draws the glyph again: what the grid used to do.
    uint32_t redraws = 0u;
    for (uint32_t i = 0u; i < 60u; i++) redraws += draw(t, 24.0f + 6.0f * (float)i / 60.0f, 1.0f, 100.0f) ? 1u : 0u;
    assert(redraws > 20u);
    ui_text_destroy(t);
    puts("text_win_test: ok");
    return 0;
}
