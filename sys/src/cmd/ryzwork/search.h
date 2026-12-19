/* SPDX-License-Identifier: GPL-3.0-only */
/* Walk from the current directory. Read directory metadata only, without
 * passing file names through shell syntax or a line-based listing. */
enum {
    SearchDepth=16, SearchLimit=20, SearchPath=4096, SearchEntries=100000
};
enum { MatchAll, MatchName, MatchStart, MatchEnd };

typedef struct SearchHit SearchHit;
struct SearchHit {
    Offset bytes;
    char *path;
};

typedef struct WorkSearch WorkSearch;
struct WorkSearch {
    int folders, count, limit, filter, comparison;
    int visited, matches, kept;
    Offset threshold;
    char *term;
    char path[SearchPath];
    SearchHit best[SearchLimit];
#ifdef RYZ_PLAN9
    Dir *parent[SearchDepth];
#endif
};

static int
search_number(char *text, Offset *out)
{
    Offset value;

    if(!*text || strlen(text)>16)return 0;
    value=0;
    for(;*text;text++){
        if(*text<'0' || *text>'9')return 0;
        value=value*10+(*text-'0');
    }
    *out=value;
    return 1;
}

static int
search_component(char *s)
{
    unsigned char *p;

    if(!*s)return 0;
    for(p=(unsigned char*)s;*p;p++)
        if(*p<' ' || *p==127 || *p=='/' ||
           (*p==0xc2 && p[1]>=0x80 && p[1]<=0x9f))return 0;
    return 1;
}

/* Internal form: search find|count|N files|folders MATCH TERM SIZE BYTES. */
static int
search_args(WorkSearch *s, int argc, char **argv)
{
    Offset n;

    if(argc!=8)return 0;
    s->folders=!strcmp(argv[3],"folders");
    if(!s->folders && strcmp(argv[3],"files"))return 0;
    s->count=!strcmp(argv[2],"count");
    if(!s->count && strcmp(argv[2],"find")){
        if(s->folders || !search_number(argv[2],&n) || !n || n>SearchLimit)return 0;
        s->limit=n;
    }
    s->term=argv[5];
    if(!search_component(s->term))return 0;
    if(!strcmp(argv[4],"named"))s->filter=MatchName;
    else if(!strcmp(argv[4],"starting"))s->filter=MatchStart;
    else if(!strcmp(argv[4],"ending"))s->filter=MatchEnd;
    else if(strcmp(argv[4],"all"))return 0;
    if(!search_number(argv[7],&s->threshold))return 0;
    if(!strcmp(argv[6],"larger"))s->comparison=1;
    else if(!strcmp(argv[6],"smaller"))s->comparison=-1;
    else if(strcmp(argv[6],"any") || s->threshold)return 0;
    return !s->folders || !s->comparison;
}

static int
search_match(WorkSearch *s, char *name, Offset bytes)
{
    int len, n;

    if(s->comparison>0 && bytes<=s->threshold)return 0;
    if(s->comparison<0 && bytes>=s->threshold)return 0;
    if(s->filter==MatchAll)return 1;
    len=strlen(name);
    n=strlen(s->term);
    if(len<n)return 0;
    if(s->filter==MatchStart)return !strncmp(name,s->term,n);
    if(s->filter==MatchEnd)return !strcmp(name+len-n,s->term);
    return !strcmp(name,s->term);
}

/* Keep at most N paths, ordered by descending byte count then path bytes. */
static int
search_keep(WorkSearch *s, Offset bytes)
{
    SearchHit *h;
    char *path;
    int i;

    s->matches++;
    if(s->count)return 1;
    path=s->path+2;
    if(!s->limit)return workprint("%s\n",path)>=0;
    h=s->best;
    for(i=0;i<s->kept;i++)
        if(bytes>h[i].bytes || (bytes==h[i].bytes && strcmp(path,h[i].path)<0))break;
    if(i==s->limit)return 1;
    path=strdup(path);
    if(!path)return 0;
    if(s->kept==s->limit)free(h[--s->kept].path);
    if(i<s->kept)memmove(h+i+1,h+i,(s->kept-i)*sizeof *h);
    h[i].bytes=bytes;
    h[i].path=path;
    s->kept++;
    return 1;
}

static int search_walk(WorkSearch*,int,int,int);

static int
search_entry(WorkSearch *s, int parent, int depth, int len, char *name, int folder, Offset bytes)
{
    int fd, n, ok;

    if(!strcmp(name,".") || !strcmp(name,".."))return 1;
    if(++s->visited>SearchEntries || !search_component(name))return 0;
    n=strlen(name);
    if(len+n+2>SearchPath)return 0;
    strcpy(s->path+len,name);
    if(folder==s->folders && search_match(s,name,bytes) && !search_keep(s,bytes))return 0;
    if(!folder || depth==SearchDepth)return 1;
#ifdef RYZ_PLAN9
    USED(parent);
    fd=open(s->path,OREAD);
#else
    fd=openat(parent,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
#endif
    if(fd<0)return 0;
    s->path[len+n]='/';
    ok=search_walk(s,fd,depth+1,len+n+1);
    close(fd);
    return ok;
}

#ifdef RYZ_PLAN9
static int
search_walk(WorkSearch *s, int fd, int depth, int len)
{
    Dir *here, *items, *d;
    int i, n, ok;

    here=dirfstat(fd);
    if(!here || !(here->mode&DMDIR)){
        free(here);
        return 0;
    }
    /* A bind can put an ancestor under another name in this namespace. */
    for(i=0;i<depth-1;i++){
        d=s->parent[i];
        if(here->type==d->type && here->dev==d->dev && here->qid.path==d->qid.path){
            free(here);
            return 1;
        }
    }
    s->parent[depth-1]=here;
    ok=1;
    while((n=dirread(fd,&items))>0){
        for(i=0;i<n;i++){
            d=items+i;
            if(d->length<0 || !search_entry(s,fd,depth,len,d->name,(d->mode&DMDIR)!=0,d->length)){
                ok=0;
                break;
            }
        }
        free(items);
        if(!ok)break;
    }
    free(here);
    return ok && n==0;
}
#else
static int
search_walk(WorkSearch *s, int fd, int depth, int len)
{
    DIR *dir;
    struct dirent *entry;
    struct stat st;
    int copy, ok;

    copy=dup(fd);
    if(copy<0)return 0;
    dir=fdopendir(copy);
    if(!dir){
        close(copy);
        return 0;
    }
    ok=0;
    for(;;){
        errno=0;
        entry=readdir(dir);
        if(!entry){
            ok=errno==0;
            break;
        }
        if(fstatat(fd,entry->d_name,&st,AT_SYMLINK_NOFOLLOW)<0 || st.st_size<0)break;
        if(!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))continue;
        if(!search_entry(s,fd,depth,len,entry->d_name,S_ISDIR(st.st_mode),st.st_size))break;
    }
    closedir(dir);
    return ok;
}
#endif

static int
workspace_search(int argc, char **argv)
{
    WorkSearch *s;
    int fd, i, ok;
    char *err;

    s=malloc(sizeof *s);
    if(!s)return workspace_error("search","out of memory");
    memset(s,0,sizeof *s);
    if(!search_args(s,argc,argv)){
        free(s);
        return workspace_error("search","invalid query, type help search");
    }
    strcpy(s->path,"./");
#ifdef RYZ_PLAN9
    fd=open(".",OREAD);
#else
    fd=open(".",O_RDONLY|O_DIRECTORY);
#endif
    ok=fd>=0 && search_walk(s,fd,1,2);
    if(fd>=0)close(fd);
    err=0;
    if(!ok)err="incomplete search, check directory access, names and search limits";
    else if(s->count)ok=workprint("%d\n",s->matches)>=0;
    else if(!s->matches)err="no matches within 16 levels";
    for(i=0;i<s->kept;i++){
        if(ok){
#ifdef RYZ_PLAN9
            ok=print("%llud\t%s\n",s->best[i].bytes,s->best[i].path)>=0;
#else
            ok=printf("%llu\t%s\n",s->best[i].bytes,s->best[i].path)>=0;
#endif
        }
        free(s->best[i].path);
    }
    free(s);
#ifndef RYZ_PLAN9
    if(fflush(stdout)!=0)ok=0;
#endif
    if(err)return workspace_error("search",err);
    return ok ? 1 : workspace_error("search","output failed");
}
