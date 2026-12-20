/* Original SA font glyphs, Nintendo labels and console diagram, cooked as RLE.
 * Resolve native button rasters at draw time, including hardcoded menu tokens.
 * Separate keys keep gameplay Y/B and menu B/Y images from sharing GPU data. */
#include "sa_controls_3ds.h"
#include "sa_lowrider.h"
#include "sa_controls_art.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
const uint8_t *sa_controls_pixels(const char*name,int menu,uint32_t*key,int*w,int*h)
{
    int found=sa_control_art_index(name);if(found<0)return NULL;
    unsigned index=(unsigned)found;
    if(index>=11)index+=2;
    if(menu && index==2)index=11; /* Square: physical Y on menu pages */
    if(menu && index==3)index=12; /* Triangle: physical B / return */
    static uint8_t *decoded[17];
    const SaControlArt*a=&sa_controls_art[index];
    if(!decoded[index]){
        uint8_t*p=malloc((size_t)a->w*a->h*4);if(!p)return NULL;
        unsigned at=0;
        for(unsigned i=0;i<a->runs;++i){unsigned value=a->data[i],n=(value&0x3fff)+1,pal=value>>14;
            while(n--){for(unsigned c=0;c<4;++c)p[4*at+c]=sa_control_palette[pal][c];++at;}}
        decoded[index]=p;
    }
    *key=0xfdc00000u+index;*w=a->w;*h=a->h;
    return decoded[index];
}

const uint8_t *sa_lowrider_pixels(const char *name, uint32_t *key, int *w, int *h)
{
    unsigned direction = sa_lowrider_direction(name);
    if (!direction) return NULL;
    /* Crop each adjacent pair from the physical X/A/B/Y diamond. Keep the
     * glyph scale and transparent gaps so the native hit ring shows through. */
    static const char *first[] = {"Circle", "cross", "Square", "triangle",
        "Circle", "Square", "Square", "Circle"};
    static const char *second[] = {NULL, NULL, NULL, NULL,
        "cross", "cross", "triangle", "triangle"};
    static const uint8_t positions[4][2][2] = {
        {{0, 0}, {20, 20}},   /* X above-left of A */
        {{0, 20}, {20, 0}},   /* B below-left of A */
        {{20, 20}, {0, 0}},   /* B below-right of Y */
        {{20, 0}, {0, 20}}    /* X above-right of Y */
    };
    static uint8_t *pixels[8];
    unsigned index = direction - 1;
    *w = *h = second[index] ? 52 : 32;
    *key = 0xfdc10000u + index;
    if (pixels[index]) return pixels[index];
    uint8_t *out = calloc((size_t)*w * *h, 4);
    if (!out) return NULL;
    for (unsigned button = 0; button < (second[index] ? 2u : 1u); ++button) {
        uint32_t glyph_key;
        int gw, gh;
        const uint8_t *glyph = sa_controls_pixels(button ? second[index] : first[index], 0,
            &glyph_key, &gw, &gh);
        if (!glyph) { free(out); return NULL; }
        unsigned dx = second[index] ? positions[index - 4][button][0] : 0;
        unsigned dy = second[index] ? positions[index - 4][button][1] : 0;
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
            uint8_t *p = out + ((size_t)(y + dy) * *w + x + dx) * 4;
            const uint8_t *g = glyph + ((size_t)y * gh / 32 * gw + x * gw / 32) * 4;
            /* The two glyph rectangles overlap. Transparent padding must
             * neither cover the ring nor erase the other button's strokes. */
            if (g[3]) memcpy(p, g, 4);
        }
    }
    pixels[index] = out;
    return out;
}
