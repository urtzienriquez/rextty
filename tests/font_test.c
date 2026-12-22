// Text shaped for the window is kept (font_shape): the same run again gives the same glyphs without shaping, what is
// kept stays under its limit, and other features forget it.

#include <epoxy/gl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#include <gtk/gtk.h>
#include <hb-ft.h>
#include <hb.h>

#include "../src/rextty.c"
#include "frontend_none.c"

#include "../src/apps/gui/emoji.h"
#include "../src/apps/gui/font.h"

#include "../src/apps/gui/font.c"

static void expect(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

// "number: some text" as a run, one character a cell
static s32 make_run(s32 number, u32 *cps, u32 *clusters)
{
    char text[128];
    s32 count = snprintf(text, sizeof text, "%08d: for (s32 i = 0; i != count; i++) { sum += items[i]; }", number);
    for (s32 i = 0; i < count; i++)
    {
        cps[i] = (u8)text[i], clusters[i] = (u32)i;
    }
    return count;
}

s32 main(void)
{
    if (font_init("monospace", 12, 1))
    {
        printf("FAIL no font: %s\n", error_message());
        return 1;
    }
    u32 cps[128], clusters[128];
    ShapedGlyph kept[128], again[128];
    s32 face = font_face_for('a', 0, false), count = make_run(1, cps, clusters);
    s32 kept_count = font_shape(face, cps, clusters, count, kept, 128);
    u64 bytes = font_state.run_bytes;
    s32 again_count = font_shape(face, cps, clusters, count, again, 128);
    expect(kept_count > 0 && again_count == kept_count && !memcmp(kept, again, (u64)kept_count * sizeof *kept),
           "the same run gives the same glyphs");
    expect(bytes > 0 && font_state.run_bytes == bytes, "the same run is not shaped again");

    bool under = true, same = true;
    s32 restarts = 0;
    for (s32 i = 2; i < 12000; i++)
    {
        u64 before = font_state.run_bytes;
        count = make_run(i, cps, clusters);
        s32 glyph_count = font_shape(face, cps, clusters, count, kept, 128);
        under &= font_state.run_bytes <= RUN_BYTES_MAX;
        if (font_state.run_bytes < before)
        {
            restarts++;
            again_count = font_shape(face, cps, clusters, count, again, 128);
            same &= again_count == glyph_count && !memcmp(kept, again, (u64)glyph_count * sizeof *kept);
        }
    }
    expect(under && restarts > 0, "what is kept starts again at its limit");
    expect(same, "the run kept first after that is whole");

    font_set_features("-calt");
    expect(font_state.run_bytes == 0, "other features forget the runs");
    expect(font_shape(face, cps, clusters, count, again, 128) > 0, "and they are shaped again");
    // characters no font has (a plane without any): looked up without a search for each, which took half a minute
    f64 start = time_now_ms();
    for (u32 cp = 0x50000; cp < 0x50000 + 10000; cp++)
    {
        font_face_for(cp, 0, false);
    }
    for (u32 cp = 0x4E00; cp < 0x4E00 + 10000; cp++) // (nor for text asked for as emoji, which no color font has)
    {
        font_face_for(cp, 0, true);
    }
    expect(time_now_ms() - start < 5000, "10000 characters without a font take no search each");
    font_free();
    FcFini(); // (its own cache, else a leak)

    if (!failures)
    {
        printf("font: all passed\n");
    }
    return failures != 0;
}
