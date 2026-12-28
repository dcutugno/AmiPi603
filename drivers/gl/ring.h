/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef GW_RING_H
#define GW_RING_H

#include <stdint.h>

/*
    The ring the PPC library writes OpenGL calls into and the server on the ARM reads them from. It lies in the
    Amiga's memory, so every field and every record is in the PPC's byte order (big-endian).

    A record is 32-bit words: the first is (call number << 16) | words in the record, then the arguments (calls.def).
    A record never wraps: one of number 0 fills the room to the end. write and read count bytes and run freely;
    their difference is what the server has not done yet.
*/

#define GW_MAGIC    0x414d4757u     /* "AMGW" */
#define GW_DATA     256             /* the records start this many bytes after the start of the ring */
#define GW_WORDS    0xffffu         /* the longest record */

struct gw_ring {
    uint32_t magic, version;        /* GW_MAGIC, GW_VERSION of calls_ops.h */
    uint32_t size;                  /* bytes of records, a power of two */
    uint32_t write;                 /* the library's */
    uint32_t read;                  /* the server's */
    uint32_t bad;                   /* the server's: number of the call it refused last, 0 if none */
    uint32_t answer;                /* bytes after the records where the server leaves pixels that were read back */
    uint32_t shown;                 /* the server's: how many Show calls it has done */
    uint32_t direct;                /* the server's: 1 if the last Show put the picture on the screen */
    uint32_t pad[7];
    uint32_t reply[32];             /* the server's: what the last call with a result gave */
};

/* Vertex arrays, as the library and the server number them */
enum { GW_VERTEX, GW_NORMAL, GW_COLOR, GW_TEXCOORD, GW_UNITS = 8, GW_ARRAYS = GW_TEXCOORD + GW_UNITS };

#define GW_BLOB     0x30000u        /* the most bytes of data in one record */

/* Sizes both sides must agree on; OpenGL's names are given by number so that this file needs no OpenGL header */

static inline unsigned gw_type_bytes(uint32_t type)
{
    switch (type) {
        case 0x1400: case 0x1401: return 1;                 /* BYTE, UNSIGNED_BYTE */
        case 0x1402: case 0x1403: return 2;                 /* SHORT, UNSIGNED_SHORT */
        case 0x1404: case 0x1405: case 0x1406: return 4;    /* INT, UNSIGNED_INT, FLOAT */
        case 0x140A: return 8;                              /* DOUBLE */
    }
    return 0;
}

/* Bytes of one pixel, 0 for what is not carried. Limit: colour index and bitmaps are not there. */
static inline unsigned gw_pixel_bytes(uint32_t format, uint32_t type)
{
    unsigned n;

    switch (type) {
        case 0x8032: case 0x8362: return 1;                                             /* 3_3_2, 2_3_3_REV */
        case 0x8363: case 0x8364: case 0x8033: case 0x8365: case 0x8034: case 0x8366: return 2;     /* the 16-bit packed kinds */
        case 0x8035: case 0x8367: case 0x8036: case 0x8368: return 4;                   /* the 32-bit packed kinds */
    }
    switch (format) {
        case 0x1908: case 0x80E1: n = 4; break;                                         /* RGBA, BGRA */
        case 0x1907: case 0x80E0: n = 3; break;                                         /* RGB, BGR */
        case 0x190A: n = 2; break;                                                      /* LUMINANCE_ALPHA */
        case 0x1909: case 0x1906: case 0x8049: case 0x1903: case 0x1904: case 0x1905:   /* LUMINANCE, ALPHA, INTENSITY, RED, GREEN, BLUE */
        case 0x1902: case 0x1901: n = 1; break;                                         /* DEPTH_COMPONENT, STENCIL_INDEX */
        default: return 0;
    }
    return n * gw_type_bytes(type);
}

/* How many values a glGet gives. Limit: the names an old game asks for; the others count as one. */
static inline unsigned gw_n_get(uint32_t pname)
{
    switch (pname) {
        case 0x0BA6: case 0x0BA7: case 0x0BA8: return 16;                               /* the three matrices */
        case 0x0BA2: case 0x0C10: case 0x0C22: case 0x0B00: case 0x0C23:                /* VIEWPORT, SCISSOR_BOX, COLOR_CLEAR_VALUE, CURRENT_COLOR, COLOR_WRITEMASK */
        case 0x0B03: case 0x0B66: case 0x0B53: case 0x0B07: return 4;                   /* CURRENT_TEXTURE_COORDS, FOG_COLOR, LIGHT_MODEL_AMBIENT, CURRENT_RASTER_POSITION */
        case 0x0B02: return 3;                                                          /* CURRENT_NORMAL */
        case 0x0B70: case 0x0D3A: case 0x0B40: case 0x0B12: case 0x0B22: return 2;      /* DEPTH_RANGE, MAX_VIEWPORT_DIMS, POLYGON_MODE, POINT_SIZE_RANGE, LINE_WIDTH_RANGE */
    }
    return 1;
}

/* How many numbers a call with a pointer carries, by the name it is given */
static inline unsigned gw_n_fog(uint32_t pname) { return pname == 0x0B66 ? 4 : 1; }             /* GL_FOG_COLOR */
static inline unsigned gw_n_texenv(uint32_t pname) { return pname == 0x2201 ? 4 : 1; }          /* GL_TEXTURE_ENV_COLOR */
static inline unsigned gw_n_texgen(uint32_t pname) { return pname == 0x2501 || pname == 0x2502 ? 4 : 1; }   /* the planes */
static inline unsigned gw_n_lightmodel(uint32_t pname) { return pname == 0x0B53 ? 4 : 1; }      /* GL_LIGHT_MODEL_AMBIENT */
static inline unsigned gw_n_material(uint32_t pname) { return pname == 0x1601 ? 1 : pname == 0x1603 ? 3 : 4; }  /* shininess, indexes */
static inline unsigned gw_n_light(uint32_t pname) { return pname == 0x1204 ? 3 : pname >= 0x1205 && pname <= 0x1209 ? 1 : 4; }  /* direction; scalars */

/* numbers to a control point of an evaluator (GL_MAP1_COLOR_4 .. GL_MAP1_VERTEX_4, GL_MAP2_ the same), 0: not one */
static inline unsigned gw_n_map(uint32_t target)
{
    static const uint8_t n[9] = { 4, 1, 3, 1, 2, 3, 4, 3, 4 };

    return (target & ~0x2fu) == 0x0D90 && (target & 15) < 9 ? n[target & 15] : 0;
}

enum { GW_ORDER = 30 };     /* the highest order of an evaluator that is carried (Mesa's GL_MAX_EVAL_ORDER) */

/* What the Query call asks for */
enum { GW_Q_TEXENV_I, GW_Q_LIGHT_F, GW_Q_LIGHT_I, GW_Q_LEVEL_F, GW_Q_LEVEL_I, GW_Q_MATERIAL_F, GW_Q_MATERIAL_I, GW_Q_TEXTURE_F, GW_Q_TEXTURE_I,
       GW_Q_PLANE, GW_Q_MAP_F };

#endif
