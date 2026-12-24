// Rasterize at build time to keep the runtime independent of FreeType.
#include <stdio.h>
#include <string.h>
#include <ft2build.h>
#include FT_FREETYPE_H

static void upload(FT_Face face, unsigned first, unsigned last, int small) {
    for (unsigned c = first; c <= last; c++) {
        if (!FT_Get_Char_Index(face, c) ||
            FT_Load_Char(face, c, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) continue;
        FT_GlyphSlot slot = face->glyph;
        FT_Bitmap *b = &slot->bitmap;
        int stride = (b->width + 3) & ~3;
        unsigned char mask[32*32] = {0};
        if (stride > 32 || b->rows > 32) continue;
        for (unsigned y = 0; y < b->rows; y++)
            memcpy(mask + y*stride, b->buffer + y*b->pitch, b->width);
        unsigned id = c + (small ? 65536 : 0);
        printf("{%u,%u,%u,%d,%d,\"", id, b->width, b->rows,
               -slot->bitmap_left, slot->bitmap_top);
        for (unsigned j = 0; j < stride*b->rows; j++) printf("\\%03o", mask[j]);
        puts("\"},");
    }
}

int main(int argc, char **argv) {
    FT_Library library;
    FT_Face face;
    if (argc != 2 || FT_Init_FreeType(&library) || FT_New_Face(library, argv[1], 0, &face)) {
        fprintf(stderr, "Cannot load font. Install adwaita-fonts or set FONT.\n");
        return 1;
    }
    FT_Set_Pixel_Sizes(face, 0, 16);
    upload(face, 32, 0x17f, 0);
    upload(face, 0x370, 0x52f, 0);
    upload(face, 0x2000, 0x206f, 0);
    upload(face, 0x2190, 0x22ff, 0);
    upload(face, 0x2500, 0x25ff, 0);
    upload(face, 0xe0a0, 0xe0d4, 0);
    FT_Set_Pixel_Sizes(face, 0, 13);
    upload(face, 32, 126, 1);
    FT_Done_Face(face);
    FT_Done_FreeType(library);
    return fflush(stdout) == EOF;
}
