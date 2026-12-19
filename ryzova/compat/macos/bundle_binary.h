/* SPDX-License-Identifier: GPL-3.0-only */
/* Included by bundle.c on both hosts and 9front. Keep slices of the input,
 * never construct an expanded tree or interpret unrelated scalar values. */
enum {
    BpLimit = 4096,
    BpAscii = 5, BpWide = 6, BpArray = 10, BpDict = 13
};

typedef struct BpObject BpObject;
struct BpObject {
    const unsigned char *payload;
    unsigned count;
    unsigned char kind, visiting, height;
};

typedef struct BpGraph BpGraph;
struct BpGraph {
    BpObject *objects;
    unsigned count, width, visited;
};

/* All offsets, counts and references must fit within the input budget.
 * Saturate before a wide field can wrap a machine unsigned. */
static unsigned
bp_uint(const unsigned char *p, unsigned width)
{
    unsigned n = 0;

    while(width--){
        n = n*256 + *p++;
        if(n > PlistLimit)
            return PlistLimit+1;
    }
    return n;
}

static int
bp_width(unsigned n)
{
    return n == 1 || n == 2 || n == 4 || n == 8;
}

static int
bp_string(BpObject *o)
{
    return o->kind == BpAscii || o->kind == BpWide;
}

static unsigned
bp_unit(BpObject *o, unsigned i)
{
    if(o->kind == BpAscii)
        return o->payload[i];
    return bp_uint(o->payload+2*i, 2);
}

static int
bp_valid_text(BpObject *o)
{
    unsigned i, c;

    for(i=0; i<o->count; i++){
        c = bp_unit(o, i);
        if(!c || (o->kind == BpAscii && c > 127))
            return 0;
        if(c >= 0xd800 && c <= 0xdfff){
            if(c >= 0xdc00 || ++i == o->count)
                return 0;
            c = bp_unit(o, i);
            if(c < 0xdc00 || c > 0xdfff)
                return 0;
        }
    }
    return 1;
}

/* The marker byte is in bounds. Return the entire encoded span, or zero.
 * Width and length checks precede every variable-sized read and product. */
static unsigned
bp_span(BpObject *o, const unsigned char *p, unsigned room, unsigned width)
{
    unsigned marker = p[0], low = marker & 15, header = 1, stride = 1, n;

    o->kind = marker >> 4;
    switch(o->kind){
    case 0:
        return marker == 8 || marker == 9; /* false, true */
    case 1:
        if(low > 4)
            return 0;
        n = 1U << low;
        break;
    case 2:
        if(low != 2 && low != 3)
            return 0;
        n = 1U << low;
        break;
    case 3:
        if(marker != 0x33)
            return 0;
        n = 8;
        break;
    case 4: /* data */
    case BpAscii:
    case BpWide:
    case BpArray:
    case BpDict:
        n = low;
        if(low == 15){
            if(room < 2 || p[1] < 0x10 || p[1] > 0x13)
                return 0;
            header = 2 + (1U << (p[1] & 15));
            if(header > room)
                return 0;
            n = bp_uint(p+2, header-2);
        }
        if(o->kind == BpWide)
            stride = 2;
        if(o->kind == BpArray)
            stride = width;
        if(o->kind == BpDict)
            stride = 2*width;
        break;
    default:
        return 0;
    }
    if(n > (room-header)/stride)
        return 0;
    o->payload = p+header;
    o->count = n;
    return header+n*stride;
}

/* Object IDs need not follow file order. Claim each byte once, including
 * the marker and length, before inspecting a string or following an edge. */
static const char *
bp_index(BpGraph *g, const unsigned char *data, unsigned table, unsigned size)
{
    unsigned char *used;
    unsigned i, j, pos, span;
    BpObject *o;
    const char *error = "invalid binary plist object or offset";

    used = malloc(table);
    if(!used)
        return "cannot allocate binary plist index";
    memset(used, 0, table);
    for(i=0; i<g->count; i++){
        pos = bp_uint(data+table+i*size, size);
        if(pos < 8 || pos >= table)
            goto done;
        o = &g->objects[i];
        span = bp_span(o, data+pos, table-pos, g->width);
        if(!span)
            goto done;
        for(j=pos; j<pos+span; j++){
            if(used[j])
                goto done;
            used[j] = 1;
        }
        if(bp_string(o) && !bp_valid_text(o)){
            error = "invalid binary plist string";
            goto done;
        }
    }
    for(i=8; i<table; i++)
        if(!used[i] && data[i] != 0x0f) /* fill */
            goto done;
    error = 0;
done:
    free(used);
    return error;
}

/* Check every reachable reference, including nested metadata. Cache subtree
 * height so shared objects cannot hide a deeper path or multiply work. */
static int
bp_visit(BpGraph *g, BpObject *o, unsigned remaining)
{
    unsigned i, id, refs, height = 1;
    BpObject *child;

    if(!remaining || o->visiting)
        return 0;
    if(o->height)
        return o->height <= remaining;
    o->visiting = 1;
    refs = 0;
    if(o->kind == BpArray)
        refs = o->count;
    if(o->kind == BpDict)
        refs = 2*o->count;
    for(i=0; i<refs; i++){
        id = bp_uint(o->payload+i*g->width, g->width);
        if(id >= g->count)
            return 0;
        child = &g->objects[id];
        if(o->kind == BpDict && i < o->count && !bp_string(child))
            return 0;
        if(!bp_visit(g, child, remaining-1))
            return 0;
        if(height <= child->height)
            height = child->height+1;
    }
    o->visiting = 0;
    o->height = height;
    g->visited++;
    return 1;
}

static const char *
bp_executable(Metadata *m, BpGraph *g, BpObject *root)
{
    static const char target[] = "CFBundleExecutable";
    BpObject *key, *value;
    unsigned i, j, c;

    /* Dictionary references are two parallel lists, keys then values.
     * All IDs and key types were checked during the graph walk. */
    for(i=0; i<root->count; i++){
        key = &g->objects[bp_uint(root->payload+i*g->width, g->width)];
        if(key->count != sizeof(target)-1)
            continue;
        for(j=0; j<key->count; j++)
            if(bp_unit(key, j) != (unsigned)target[j])
                break;
        if(j != key->count)
            continue;
        if(m->found)
            return "duplicate CFBundleExecutable";
        value = &g->objects[bp_uint(root->payload+(root->count+i)*g->width, g->width)];
        if(!bp_string(value))
            return "CFBundleExecutable must be a string";
        if(value->count > NameLimit)
            return "binary plist executable too long";
        for(j=0; j<value->count; j++){
            c = bp_unit(value, j);
            if(c > 127)
                return "unsafe CFBundleExecutable filename";
            m->name[j] = c;
        }
        m->name[j] = 0;
        m->found = 1;
    }
    return 0;
}

static const char *
parse_binary(Metadata *m, const unsigned char *data, unsigned bytes)
{
    BpGraph g = {0};
    const unsigned char *trailer;
    const char *error;
    unsigned size, top, table;

    if(bytes < 8 || memcmp(data, "bplist00", 8))
        return "unsupported binary plist version";
    if(bytes < 8+32)
        return "truncated binary plist";
    trailer = data+bytes-32;
    size = trailer[6];
    g.width = trailer[7];
    g.count = bp_uint(trailer+8, 8);
    top = bp_uint(trailer+16, 8);
    table = bp_uint(trailer+24, 8);
    if(bp_uint(trailer, 6) || !bp_width(size) || !bp_width(g.width) ||
       !g.count || g.count > BpLimit || top >= g.count ||
       table <= 8 || table + size*g.count != bytes-32 ||
       (g.width == 1 && g.count > 256))
        return "invalid binary plist trailer or object limit";
    g.objects = malloc(g.count*sizeof(BpObject));
    if(!g.objects)
        return "cannot allocate binary plist objects";
    memset(g.objects, 0, g.count*sizeof(BpObject));
    error = bp_index(&g, data, table, size);
    if(!error){
        if(g.objects[top].kind != BpDict)
            error = "expected binary plist root dictionary";
        else if(!bp_visit(&g, &g.objects[top], MaxDepth) || g.visited != g.count)
            error = "invalid binary plist references or nesting limit";
        else
            error = bp_executable(m, &g, &g.objects[top]);
    }
    free(g.objects);
    return error;
}
