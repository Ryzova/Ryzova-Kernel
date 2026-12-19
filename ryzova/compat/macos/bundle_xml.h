/* SPDX-License-Identifier: GPL-3.0-only */
/* Native XML tokenizer for the shared plist state machine in bundle.c.
 * The input has a checked 64 KiB bound, no embedded NUL and one terminator.
 * Accept UTF-8 text and the literal Apple prolog below. */

static int
xml_take(char **cursor, const char *literal)
{
    long n;

    n = strlen(literal);
    if(strncmp(*cursor, literal, n))
        return 0;
    *cursor += n;
    return 1;
}

static int
xml_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int
xml_char(int c)
{
    return xml_space(c) || (c>=32 && c<=0xd7ff) ||
        (c>=0xe000 && c<=0xfffd) || (c>=0x10000 && c<=0x10ffff);
}

/* XML 1.0 character ranges and shortest-form UTF-8. Validate even ignored
 * values and comments. No locale or platform-specific rune conversion. */
static int
xml_utf8(unsigned char *s, unsigned n)
{
    unsigned i;
    int c, more, minimum;

    for(i=0; i<n; ){
        c = s[i++];
        if(c<128){
            if(!xml_char(c))
                return 0;
            continue;
        }
        if(c<0xc2 || c>0xf4)
            return 0;
        more = c<0xe0 ? 1 : c<0xf0 ? 2 : 3;
        minimum = more==1 ? 0x80 : more==2 ? 0x800 : 0x10000;
        c &= 0x3f >> more;
        while(more--){
            if(i==n || (s[i]&0xc0)!=0x80)
                return 0;
            c = (c<<6) | (s[i++]&63);
        }
        if(c<minimum || !xml_char(c))
            return 0;
    }
    return 1;
}

/* No general entity expansion. Decode only the five built-ins and
 * numeric references to valid XML characters. */
static int
xml_reference(char **cursor)
{
    char *p, *digits;
    int base, digit, value;

    if(xml_take(cursor, "amp;")) return '&';
    if(xml_take(cursor, "lt;")) return '<';
    if(xml_take(cursor, "gt;")) return '>';
    if(xml_take(cursor, "quot;")) return '"';
    if(xml_take(cursor, "apos;")) return '\'';
    if(!xml_take(cursor, "#"))
        return 0;
    base = xml_take(cursor, "x") ? 16 : 10;
    digits = *cursor;
    value = 0;
    for(p=digits; *p!=';'; p++){
        if(*p>='0' && *p<='9')
            digit = *p-'0';
        else if(base==16 && *p>='a' && *p<='f')
            digit = *p-'a'+10;
        else if(base==16 && *p>='A' && *p<='F')
            digit = *p-'A'+10;
        else
            return 0;
        value = value*base + digit;
        if(value > 0x10ffff)
            return 0;
    }
    if(p==digits || !xml_char(value))
        return 0;
    *cursor = p+1;
    return value;
}

static void
xml_emit(Metadata *m, int value)
{
    char text[4];
    int n, i;

    n = value<128 ? 1 : value<0x800 ? 2 : value<0x10000 ? 3 : 4;
    for(i=n-1; i>0; i--){
        text[i] = 0x80 | (value&63);
        value >>= 6;
    }
    text[0] = value | (n==1 ? 0 : n==2 ? 0xc0 : n==3 ? 0xe0 : 0xf0);
    characters(m, text, n);
}

static const char *
parse_xml(Metadata *m, char *data, unsigned bytes)
{
    static const char apple[] = "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">";
    static const char bad[] = "malformed or unsupported XML Info.plist";
    static const char *attributes[3] = {0};
    char tags[MaxDepth][9], tag[9], *p, *q;
    int root, dtd, closing, empty, c;

    if(!xml_utf8((unsigned char*)data, bytes))
        return "invalid UTF-8 XML character";
    p = data;
    xml_take(&p, "\xef\xbb\xbf");
    if(xml_take(&p, "<?xml version=\"1.0\"")){
        xml_take(&p, " encoding=\"UTF-8\"");
        if(!xml_take(&p, "?>"))
            return bad;
    }
    root = dtd = 0;
    while(*p && !m->error){
        if(xml_take(&p, "<!--")){
            q = strstr(p, "--");
            if(!q || q[2]!='>')
                return bad;
            p = q+3;
        }else if(!m->depth && xml_space(*p)){
            p++;
        }else if(!strncmp(p, "<!DOCTYPE", 9)){
            if(root || dtd || !xml_take(&p, apple))
                return "unsupported XML doctype or entity declaration";
            dtd = 1;
        }else if(m->depth && xml_take(&p, "<![CDATA[")){
            q = strstr(p, "]]>");
            if(!q)
                return bad;
            characters(m, p, q-p);
            p = q+3;
        }else if(xml_take(&p, "<")){
            closing = xml_take(&p, "/");
            q = p;
            while(*p>='a' && *p<='z')
                p++;
            if(p==q || p-q>8)
                return bad;
            memcpy(tag, q, p-q);
            tag[p-q] = 0;
            if(!closing && !m->depth)
                xml_take(&p, " version=\"1.0\"");
            while(xml_space(*p))
                p++;
            empty = !closing && xml_take(&p, "/");
            if(!xml_take(&p, ">"))
                return bad;
            if(closing){
                if(!m->depth || strcmp(tags[m->depth-1], tag))
                    return bad;
                finish(m, tag);
            }else{
                if(!m->depth && root)
                    return bad;
                root = 1;
                start(m, tag, attributes);
                if(m->error)
                    return m->error;
                strcpy(tags[m->depth-1], tag);
                if(empty)
                    finish(m, tag);
            }
        }else if(!m->depth)
            return bad;
        else if(xml_take(&p, "&")){
            c = xml_reference(&p);
            if(!c)
                return "unsupported XML entity";
            xml_emit(m, c);
        }else{
            q = p;
            while(*p && *p!='<' && *p!='&'){
                if(!strncmp(p, "]]>", 3))
                    return bad;
                p++;
            }
            characters(m, q, p-q);
        }
    }
    if(m->error)
        return m->error;
    return !root || m->depth ? bad : 0;
}
