/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef MAC_PLAN9
#include <u.h>
#include <libc.h>
#define MAC_NATIVE_XML
#else
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "bundle.h"
#include "bundle_text.h"

#ifdef MAC_NATIVE_XML
#define EVENT
#else
#include <expat.h>
#define EVENT XMLCALL
#endif

enum { MaxDepth = 16 };
enum { BundleUtf8, BundleBE, BundleLE };

/* Dictionary frames alternate between a key and its value. Only the
 * immediate children of the root dictionary can select an executable. */
enum {
    Plist, PlistFull, Dict, WantValue, WantExecutable, Array,
    Key, Scalar, Boolean, Executable
};

typedef struct Metadata Metadata;
struct Metadata {
#ifndef MAC_NATIVE_XML
    XML_Parser parser;
#endif
    const char *error;
    int stack[MaxDepth];
    unsigned depth, used;
    char key[NameLimit+1], *name;
    int found, encoding;
};

/* The parser receives UTF-8. Compare any declaration with the original
 * wire encoding so conversion cannot disguise a conflicting prolog. */
static int
bundle_encoding(Metadata *m, const char *encoding)
{
    if(m->encoding == BundleUtf8)
        return !strcmp(encoding, "UTF-8") || !strcmp(encoding, "utf-8");
    if(!strcmp(encoding, "UTF-16") || !strcmp(encoding, "utf-16"))
        return 1;
    if(m->encoding == BundleLE)
        return !strcmp(encoding, "UTF-16LE") || !strcmp(encoding, "utf-16le");
    return !strcmp(encoding, "UTF-16BE") || !strcmp(encoding, "utf-16be");
}

static void
plist_reject(Metadata *m, const char *error)
{
    m->error = error;
#ifndef MAC_NATIVE_XML
    XML_StopParser(m->parser, XML_FALSE);
#endif
}

#ifndef MAC_NATIVE_XML
/* Accept the conventional declaration as a label. Never load its DTD.
 * No external entity handler is installed and internal subsets are banned. */
static void XMLCALL
doctype(void *ctx, const char *name, const char *system, const char *public_id, int subset)
{
    if(subset || strcmp(name, "plist") || !system || !public_id ||
       strcmp(public_id, "-//Apple//DTD PLIST 1.0//EN") ||
       strcmp(system, "http://www.apple.com/DTDs/PropertyList-1.0.dtd"))
        plist_reject(ctx, "unsupported XML doctype or entity declaration");
}

static void XMLCALL
skipped_entity(void *ctx, const char *name, int parameter)
{
    (void)name;
    (void)parameter;
    /* With an unfetched external DTD, Expat may skip an unknown entity
     * instead of reporting malformed XML. Never concatenate around it. */
    plist_reject(ctx, "unsupported XML entity");
}

static void XMLCALL
instruction(void *ctx, const char *target, const char *data)
{
    (void)target;
    (void)data;
    plist_reject(ctx, "unsupported XML processing instruction");
}

static void XMLCALL
declaration(void *ctx, const char *version, const char *encoding, int standalone)
{
    (void)standalone;
    if(strcmp(version, "1.0") ||
       (encoding && !bundle_encoding(ctx, encoding)))
        plist_reject(ctx, "unsupported XML version or encoding");
}

#endif

static void EVENT
start(void *ctx, const char *tag, const char **attributes)
{
    Metadata *m = ctx;
    int *parent, child;

    if(m->depth == MaxDepth){
        plist_reject(m, "XML plist nesting limit exceeded");
        return;
    }
    if(!m->depth){
        if(strcmp(tag, "plist") || (attributes[0] &&
           (strcmp(attributes[0], "version") || strcmp(attributes[1], "1.0") || attributes[2])))
            goto unsupported;
        m->stack[m->depth++] = Plist;
        return;
    }
    if(attributes[0])
        goto unsupported;
    parent = &m->stack[m->depth-1];
    switch(*parent){
    case Plist:
        if(strcmp(tag, "dict"))
            goto unsupported;
        *parent = PlistFull;
        child = Dict;
        break;
    case Dict:
        if(strcmp(tag, "key"))
            goto unsupported;
        *parent = WantValue;
        m->used = 0;
        child = Key;
        break;
    case WantExecutable:
        if(strcmp(tag, "string")){
            plist_reject(m, "CFBundleExecutable must be a string");
            return;
        }
        *parent = Dict;
        m->used = 0;
        child = Executable;
        break;
    case WantValue:
    case Array:
        if(*parent == WantValue)
            *parent = Dict;
        if(!strcmp(tag, "dict"))
            child = Dict;
        else if(!strcmp(tag, "array"))
            child = Array;
        else if(!strcmp(tag, "true") || !strcmp(tag, "false"))
            child = Boolean;
        else if(!strcmp(tag, "string") || !strcmp(tag, "integer") ||
                !strcmp(tag, "real") || !strcmp(tag, "data") || !strcmp(tag, "date"))
            child = Scalar;
        else
            goto unsupported;
        break;
    default:
        goto unsupported;
    }
    m->stack[m->depth++] = child;
    return;

unsupported:
    plist_reject(m, "unsupported XML plist structure");
}

static void EVENT
characters(void *ctx, const char *s, int length)
{
    Metadata *m = ctx;
    int frame;
    char *out;
    int i;

    if(!m->depth || m->error)
        return;
    frame = m->stack[m->depth-1];
    if(frame == Scalar || (frame == Key && m->depth != 3))
        return;
    if(frame != Key && frame != Executable){
        for(i=0; i<length; i++)
            if(!strchr(" \t\r\n", s[i])){
                plist_reject(m, "unexpected XML plist text");
                return;
            }
        return;
    }
    /* XML readers may split text at character references or comments. */
    if((unsigned)length > NameLimit-m->used){
        plist_reject(m, "XML plist key or executable too long");
        return;
    }
    out = frame == Key ? m->key : m->name;
    memcpy(out+m->used, s, length);
    m->used += length;
}

static void EVENT
finish(void *ctx, const char *tag)
{
    Metadata *m = ctx;
    int frame;
    (void)tag;

    /* An empty element can still deliver its end event after a stop. */
    if(m->error)
        return;
    frame = m->stack[--m->depth];
    if(frame == Plist || frame == WantValue || frame == WantExecutable){
        plist_reject(m, "incomplete XML plist");
    }else if(frame == Key && m->depth == 2){
        m->key[m->used] = 0;
        if(!strcmp(m->key, "CFBundleExecutable")){
            if(m->found)
                plist_reject(m, "duplicate CFBundleExecutable");
            else
                m->stack[m->depth-1] = WantExecutable;
        }
    }else if(frame == Executable){
        m->name[m->used] = 0;
        m->found = 1;
    }
}

#ifdef MAC_NATIVE_XML
#include "bundle_xml.h"
#else
static const char *
parse_xml(Metadata *m, char *data, unsigned bytes)
{
    enum XML_Status status;

    m->parser = XML_ParserCreate("UTF-8");
    if(!m->parser)
        return "cannot allocate XML parser";
    XML_SetUserData(m->parser, m);
    XML_SetXmlDeclHandler(m->parser, declaration);
    XML_SetStartDoctypeDeclHandler(m->parser, doctype);
    XML_SetSkippedEntityHandler(m->parser, skipped_entity);
    XML_SetProcessingInstructionHandler(m->parser, instruction);
    XML_SetElementHandler(m->parser, start, finish);
    XML_SetCharacterDataHandler(m->parser, characters);
    status = XML_Parse(m->parser, data, bytes, XML_TRUE);
    XML_ParserFree(m->parser);
    if(m->error)
        return m->error;
    if(status != XML_STATUS_OK)
        return "malformed or unsupported XML Info.plist";
    return NULL;
}
#endif

#include "bundle_binary.h"

static const char *
bundle_xml_input(Metadata *m, char *data, unsigned bytes)
{
    char *text;
    const char *error;
    int n;

    if(bytes >= 2 && !memcmp(data, "\xff\xfe", 2))
        m->encoding = BundleLE;
    else if(bytes >= 2 && !memcmp(data, "\xfe\xff", 2))
        m->encoding = BundleBE;
    else{
        if(memchr(data, 0, bytes))
            return "expected UTF-8 XML or BOM-marked UTF-16 XML";
        data[bytes] = 0;
        return parse_xml(m, data, bytes);
    }
    text = malloc(PlistLimit+1);
    if(!text)
        return "cannot allocate UTF-16 XML buffer";
    n = bundle_utf16((const unsigned char*)data+2, bytes-2, m->encoding == BundleLE,
                     text, PlistLimit);
    if(n == -2)
        error = "decoded XML Info.plist exceeds 64 KiB";
    else if(n < 0 || (n >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)))
        error = "invalid UTF-16 XML Info.plist";
    else
        error = parse_xml(m, text, n);
    free(text);
    return error;
}

const char *
mac_bundle_name(char *data, unsigned bytes, char *name)
{
    Metadata m = {0};
    const char *error;

    if(bytes > PlistLimit)
        return "Info.plist exceeds 64 KiB";
    m.name = name;
    if(bytes >= 6 && !memcmp(data, "bplist", 6))
        error = parse_binary(&m, (const unsigned char*)data, bytes);
    else
        error = bundle_xml_input(&m, data, bytes);
    if(error)
        return error;
    if(!m.found)
        return "missing top-level CFBundleExecutable";
    if(!bundle_basename(name))
        return "unsafe CFBundleExecutable filename";
    return 0;
}

#ifndef MAC_PLAN9
static const int ReadFlags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY;

static int
regular(int dir, const char *name)
{
    struct stat st;
    int fd = openat(dir, name, ReadFlags);
    if(fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1)){
        close(fd);
        return -1;
    }
    return fd;
}

static const char *
metadata(int contents, char *name)
{
    int fd;
    char *data;
    const char *error;
    unsigned used = 0;
    ssize_t n;

    fd = regular(contents, "Info.plist");
    if(fd < 0)
        return "cannot open regular Info.plist";
    data = malloc(PlistLimit+1);
    if(!data){
        close(fd);
        return "cannot allocate plist buffer";
    }
    while(used <= PlistLimit && (n = read(fd, data+used, PlistLimit+1-used)) > 0)
        used += n;
    close(fd);
    if(n < 0)
        error = "cannot read Info.plist";
    else
        error = mac_bundle_name(data, used, name);
    free(data);
    return error;
}

int
mac_bundle_open(const char *path, const char **error)
{
    char name[NameLimit+1];
    struct stat st;
    int root, contents, macos, fd;
    size_t len = strlen(path);

    *error = NULL;
    /* A trailing slash otherwise makes a symlink into an intermediate
     * component, where O_NOFOLLOW no longer applies. */
    if(len && path[len-1] == '/'){
        char *directory;
        while(len > 1 && path[len-1] == '/')
            len--;
        directory = strndup(path, len);
        root = directory ? open(directory, ReadFlags | O_DIRECTORY) : -1;
        free(directory);
    }else
        root = open(path, ReadFlags);
    if(root < 0 || fstat(root, &st)){
        if(root >= 0)
            close(root);
        *error = "cannot open image or bundle";
        return -1;
    }
    if(S_ISREG(st.st_mode))
        return root;
    if(!S_ISDIR(st.st_mode) || len < 4 || memcmp(path+len-4, ".app", 4)){
        close(root);
        *error = "expected a Mach-O file or .app directory";
        return -1;
    }
    /* Each lookup below the caller's root is exactly one component. */
    contents = openat(root, "Contents", ReadFlags | O_DIRECTORY);
    close(root);
    if(contents < 0){
        *error = "cannot open bundle Contents";
        return -1;
    }
    *error = metadata(contents, name);
    if(*error){
        close(contents);
        return -1;
    }
    macos = openat(contents, "MacOS", ReadFlags | O_DIRECTORY);
    close(contents);
    if(macos < 0){
        *error = "cannot open Contents/MacOS";
        return -1;
    }
    fd = regular(macos, name);
    close(macos);
    if(fd < 0)
        *error = "cannot open regular bundle executable";
    return fd;
}
#endif
