/* SPDX-License-Identifier: GPL-3.0-only */
/* Included by bundle.c. Use identical byte-level codecs on both runtimes,
 * independent of the host locale, wchar_t size and file server. */
static int
bundle_next(const unsigned char **cursor, const unsigned char *end)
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

/* Encode one validated scalar. */
static unsigned
bundle_encode(char *text, unsigned value)
{
    unsigned n, i;

    n = value<128 ? 1 : value<0x800 ? 2 : value<0x10000 ? 3 : 4;
    for(i=n-1; i>0; i--){
        text[i] = 0x80 | (value&63);
        value >>= 6;
    }
    text[0] = value | (n==1 ? 0 : n==2 ? 0xc0 : n==3 ? 0xe0 : 0xf0);
    return n;
}

static unsigned
bundle_unit(const unsigned char *p, int little)
{
    if(little)
        return p[0] | (p[1]<<8);
    return (p[0]<<8) | p[1];
}

/* Validate only when out is absent. Otherwise reserve limit+1 bytes.
 * Return -1 for invalid input, -2 for overflow, or the UTF-8 byte count. */
static int
bundle_utf16(const unsigned char *p, unsigned bytes, int little, char *out, unsigned limit)
{
    unsigned c, low, n, used = 0;
    char text[4];

    if(bytes & 1)
        return -1;
    while(bytes){
        c = bundle_unit(p, little);
        p += 2;
        bytes -= 2;
        if(!c)
            return -1;
        if(c >= 0xd800 && c <= 0xdfff){
            if(c >= 0xdc00 || !bytes)
                return -1;
            low = bundle_unit(p, little);
            if(low < 0xdc00 || low > 0xdfff)
                return -1;
            c = 0x10000 + ((c-0xd800)<<10) + low-0xdc00;
            p += 2;
            bytes -= 2;
        }
        n = bundle_encode(text, c);
        if(out){
            if(n > limit-used)
                return -2;
            memcpy(out+used, text, n);
        }
        used += n;
    }
    if(out)
        out[used] = 0;
    return used;
}

typedef struct BundleRange BundleRange;
struct BundleRange {
    unsigned first, last;
};

/* Deliberately limited to selected letters, decimal digits and marks.
 * No case folding, compatibility mappings or normalization on lookup. */
static const BundleRange bundle_letters[] = {
    {0x30,0x39}, {0x41,0x5a}, {0x61,0x7a},
    {0xc0,0xd6}, {0xd8,0xf6}, {0xf8,0x131}, {0x134,0x13e},
    {0x141,0x148}, {0x14a,0x17e},
    {0x391,0x3a1}, {0x3a3,0x3ce}, {0x400,0x45f},
    {0x904,0x939}, {0x93d,0x93d}, {0x950,0x950}, {0x960,0x961}, {0x966,0x96f},
    {0xb83,0xb83}, {0xb85,0xb8a}, {0xb8e,0xb90}, {0xb92,0xb95}, {0xb99,0xb9a},
    {0xb9c,0xb9c}, {0xb9e,0xb9f}, {0xba3,0xba4}, {0xba8,0xbaa}, {0xbae,0xbb9},
    {0xbd0,0xbd0}, {0xbe6,0xbef},
    {0xd85,0xd96}, {0xd9a,0xdb1}, {0xdb3,0xdbb}, {0xdbd,0xdbd}, {0xdc0,0xdc6},
    {0xde6,0xdef},
    {0x3041,0x3096}, {0x30a1,0x30fa}, {0x30fc,0x30fc},
    {0x3400,0x4dbf}, {0x4e00,0x9fff}, {0xac00,0xd7a3}, {0x20000,0x2a6df}
};

static const BundleRange bundle_marks[] = {
    {0x300,0x30c}, {0x900,0x903}, {0x93a,0x93c}, {0x93e,0x94f},
    {0x951,0x957}, {0x962,0x963},
    {0xb82,0xb82}, {0xbbe,0xbc2}, {0xbc6,0xbc8}, {0xbca,0xbcd}, {0xbd7,0xbd7},
    {0xd81,0xd83}, {0xdca,0xdca}, {0xdcf,0xdd4}, {0xdd6,0xdd6}, {0xdd8,0xddf},
    {0xdf2,0xdf3}, {0x3099,0x309a}
};

static int
bundle_contains(const BundleRange *ranges, unsigned count, unsigned c)
{
    unsigned i;

    for(i=0; i<count && ranges[i].first<=c; i++)
        if(c <= ranges[i].last)
            return 1;
    return 0;
}

static int
bundle_basename(const char *name)
{
    const unsigned char *p = (const unsigned char*)name, *end;
    int c, base = 0;

    end = p+strlen(name);
    if(p == end || *p == ' ' || end[-1] == ' ' || !strcmp(name, ".") || !strcmp(name, ".."))
        return 0;
    while(p < end){
        c = bundle_next(&p, end);
        if(c <= 0)
            return 0;
        if(c < 128 && strchr(" ._+-", c))
            base = 0;
        else if(bundle_contains(bundle_letters, sizeof bundle_letters/sizeof(BundleRange), c))
            base = 1;
        else if(!base || !bundle_contains(bundle_marks, sizeof bundle_marks/sizeof(BundleRange), c))
            return 0;
    }
    return 1;
}
