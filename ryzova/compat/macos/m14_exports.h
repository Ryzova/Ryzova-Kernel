/* SPDX-License-Identifier: GPL-3.0-only */
/* Internal to m8_image.c. Every install name is a key in the supplied set.
 * In particular, @rpath never initiates a directory search. */
static const char *
install_key(const Byte *cmd, U32 size)
{
    const char *key;
    U32 i, off=u32(cmd+8);
    if(off<24 || off>=size || size-off<15 || memcmp(cmd+off,"@rpath/",7))
        return 0;
    key=(const char *)cmd+off;
    for(i=7;i<size-off && i<Mac14Name && key[i];i++){
        int c=key[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
             (c>='0' && c<='9') || c=='_' || c=='-' || (i>7 && c=='.')))
            return 0;
    }
    if(i>=size-off || i>=Mac14Name || i<=13 || strcmp(key+i-6,".dylib"))
        return 0;
    return key;
}

static int
trie_uint(const Byte *p, U32 end, U32 *at, U32 *out)
{
    U32 shift, b, value=0;
    for(shift=0; shift<=28 && *at<end; shift+=7){
        b=p[(*at)++];
        if(shift==28 && b>15)return 0;
        value|=(b&127)<<shift;
        if(!(b&128)){
            *out=value;
            return !shift || b!=0;
        }
    }
    return 0;
}

U64
mac14_lookup(const Mac14Object *o, const char *name)
{
    U32 i;
    for(i=0;i<o->symbols;i++)
        if(!strcmp(o->symbol[i].name,name))
            return MAC8_BASE+o->base+o->symbol[i].offset;
    return 0;
}

/* A queue avoids guest-controlled recursion on the native stack. Check
 * disjoint node extents, unique edge initials and forward-only children.
 * Only regular function exports in the validated __text section qualify. */
typedef struct TrieNode TrieNode;
struct TrieNode {
    U32 start, end;
    char key[Mac14Name];
};

static int
read_exports(Mac14Object *o, TrieNode *nodes)
{
    const Byte *p=o->file.bytes+o->exports;
    U32 n=1, i, j, at, end=o->export_bytes, size, value, flags, children, k;
    Byte initial[128];
    TrieNode *node, *child;
    Mac14Symbol *s;
    if(!end || end>65536)return 0;
    nodes[0].start=0;
    nodes[0].key[0]=0;
    for(i=0;i<n;i++){
        node=&nodes[i];
        at=node->start;
        if(!trie_uint(p,end,&at,&size) || !span(end,at,size))return 0;
        if(size){
            U32 stop=at+size;
            if(node->key[0]!='_' || !node->key[1] || o->symbols>=Mac14Exports ||
               !trie_uint(p,stop,&at,&flags) || flags ||
               !trie_uint(p,stop,&at,&value) || at!=stop ||
               !within(o->text,o->text_size,value,o->plan.page==4096?1:4) ||
               (o->plan.page!=4096 && value%4))return 0;
            s=&o->symbol[o->symbols++];
            memmove(s->name,node->key,strlen(node->key)+1);
            s->offset=value;
        }
        if(at==end)return 0;
        children=p[at++];
        if((!children && !size) || children>2*Mac14Exports-n)return 0;
        memset(initial,0,sizeof initial);
        while(children--){
            if(at>=end || p[at]<33 || p[at]>126 || initial[p[at]])return 0;
            initial[p[at]]=1;
            child=&nodes[n++];
            k=strlen(node->key);
            memmove(child->key,node->key,k);
            while(at<end && p[at]){
                if(k+1>=Mac14Name || p[at]<33 || p[at]>126)return 0;
                child->key[k++]=p[at++];
            }
            child->key[k]=0;
            if(at==end)return 0;
            at++;
            if(!trie_uint(p,end,&at,&value) || value<at || value>=end)return 0;
            child->start=value;
        }
        node->end=at;
        for(j=0;j<i;j++)
            if(nodes[j].start<at && node->start<nodes[j].end)return 0;
    }
    return o->symbols!=0;
}

/* Two-level namespace. A private import can never fall back to a service
 * of the same name, or to another supplied library. */
static U64
private_bind(Mac14Object *o, U32 ordinal, const Byte *name)
{
    if(!o || !ordinal || ordinal>o->dependencies || !o->provider[ordinal])return 0;
    return mac14_lookup(o->provider[ordinal],(const char *)name);
}
