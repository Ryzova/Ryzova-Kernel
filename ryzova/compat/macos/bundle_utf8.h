/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_COMPACT_UTF8_H
#define RYZ_COMPACT_UTF8_H
/* Bounded UTF-8 scalar decoder for plist names and Core launch text. */
static int
compact_utf8_next(const unsigned char **cursor, const unsigned char *end)
{
    const unsigned char *p = *cursor;
    int c, more, minimum;

    if(p == end)
        return -1;
    c = *p++;
    if(c >= 128){
        if(c < 0xc2 || c > 0xf4)
            return -1;
        more = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        minimum = more == 1 ? 0x80 : more == 2 ? 0x800 : 0x10000;
        c &= 0x3f >> more;
        while(more--){
            if(p == end || (*p & 0xc0) != 0x80)
                return -1;
            c = (c<<6) | (*p++ & 63);
        }
        if(c < minimum || (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
            return -1;
    }
    *cursor = p;
    return c;
}

#endif
