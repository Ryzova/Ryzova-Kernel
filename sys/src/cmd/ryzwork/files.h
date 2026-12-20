/* SPDX-License-Identifier: GPL-3.0-only */
/* English file operations. Never use mv or a replacing rename for a new name. */
#ifndef RYZ_PLAN9
#ifdef __linux__
#ifndef RENAME_NOREPLACE
/* The host tool selects POSIX interfaces, which hide this Linux extension. */
#define RENAME_NOREPLACE 1
extern int renameat2(int, const char*, int, const char*, unsigned int);
#endif
#endif
#endif

/* The translator supplies ./ followed by a path in the caller's namespace.
 * Check the helper boundary as well, including each final component. */
static int
file_path(char *path)
{
    char *p, *end;
    int n;

    if(strncmp(path,"./",2) || strlen(path)>=WorkPath || !workspace_path(path+1))
        return 0;
    for(p=path+2;;p=end+1){
        end=strchr(p,'/');
        n=end ? (int)(end-p) : (int)strlen(p);
        if(!n || (n==1 && *p=='.') || (n==2 && p[0]=='.' && p[1]=='.'))
            return 0;
        if(!end)return 1;
    }
}

/* Without text the new file stays empty. With text write exactly one line. */
static int
file_new(char *path,char *text)
{
    int fd,ok,ours;
    long n,k,off;
#ifdef RYZ_PLAN9
    Dir *created,*current;
#else
    struct stat created,current;
#endif

    if(text && (strchr(text,'\n') || strchr(text,'\r') || strlen(text)>8192))
        return workspace_error("file","expected one line of text");
#ifdef RYZ_PLAN9
    fd=create(path,OWRITE|OEXCL,0600);
#else
    fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
#endif
    if(fd<0)return workspace_error("file","name already in use or cannot create file");
    ok=1;
    if(text){
        n=strlen(text);
        for(off=0;off<n;off+=k){
            k=write(fd,text+off,n-off);
            if(k<=0){ok=0;break;}
        }
        if(ok && write(fd,"\n",1)!=1)ok=0;
    }
    /* If a writer has renamed the new file while it was open, leave any
     * replacement at the original path alone on an I/O failure. */
#ifdef RYZ_PLAN9
    created=dirfstat(fd);
    if(close(fd)<0)ok=0;
    if(!ok){
        current=dirstat(path);
        ours=created && current && created->type==current->type &&
             created->dev==current->dev && created->qid.path==current->qid.path;
        free(current);
    }
    free(created);
#else
    ours=fstat(fd,&created)==0;
    if(close(fd)<0)ok=0;
    if(!ok)
        ours=ours && lstat(path,&current)==0 && created.st_dev==current.st_dev &&
             created.st_ino==current.st_ino;
#endif
    if(!ok){
        if(!ours || remove(path)<0)
            return workspace_error("file","write failed, check the incomplete new file");
        return workspace_error("file","could not finish writing the new file");
    }
    return 1;
}

/* Query metadata only. Do not read from a device or wait on a pipe. */
static int
file_stat(char *path,int *folder,Offset *bytes)
{
#ifdef RYZ_PLAN9
    Dir *d;

    d=dirstat(path);
    if(!d)return 0;
    *folder=(d->mode&DMDIR)!=0;
    *bytes=d->length;
    free(d);
#else
    struct stat st;

    if(lstat(path,&st)<0 || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)))return 0;
    *folder=S_ISDIR(st.st_mode);
    *bytes=st.st_size;
#endif
    return 1;
}

static int
file_rename(char *path,char *name)
{
    char dest[WorkPath];
    int n;
#ifdef RYZ_PLAN9
    Dir change,*existing;
#endif

    n=strrchr(path,'/')-path+1;
    if(!search_component(name) || !strcmp(name,".") || !strcmp(name,"..") ||
       n+strlen(name)>=sizeof dest)
        return workspace_error("rename","expected a new name in the same folder");
    memmove(dest,path,n);
    strcpy(dest+n,name);
#ifdef RYZ_PLAN9
    /* A 9P wstat changes only the basename. The file server must also
     * reject a collision if the name appears after the initial check. */
    existing=dirstat(dest);
    if(existing){
        free(existing);
        return workspace_error("rename","new name is already in use");
    }
    nulldir(&change);
    change.name=name;
    if(dirwstat(path,&change)>=0)return 1;
#else
#ifdef __linux__
    if(renameat2(AT_FDCWD,path,AT_FDCWD,dest,RENAME_NOREPLACE)==0)return 1;
#else
    return workspace_error("rename","no non-replacing rename on this host");
#endif
#endif
    return workspace_error("rename","name already in use or rename unavailable");
}

/* ryzwork file new ./PATH [TEXT] | details ./PATH | rename file|folder ./PATH NAME */
static int
workspace_file(int argc,char **argv)
{
    char *path;
    int folder,renameop;
    Offset bytes;

    if(argc<4)goto usage;
    renameop=!strcmp(argv[2],"rename");
    if(renameop){
        if(argc!=6 || (strcmp(argv[3],"file") && strcmp(argv[3],"folder")))goto usage;
        path=argv[4];
    }else
        path=argv[3];
    if(!file_path(path))return workspace_error("file","expected a relative path");
    if(!strcmp(argv[2],"new") && (argc==4 || argc==5))
        return file_new(path,argc==5 ? argv[4] : 0);
    if(!renameop && (argc!=4 || strcmp(argv[2],"details")))goto usage;
    if(!file_stat(path,&folder,&bytes))
        return workspace_error("file","cannot inspect file or folder");
    if(renameop){
        if(strcmp(argv[3],folder ? "folder" : "file"))
            return workspace_error("rename","wrong file or folder type");
        return file_rename(path,argv[5]);
    }
    if(folder)return workprint("type folder\n")>=0;
#ifdef RYZ_PLAN9
    return print("type file\nbytes %llud\n",bytes)>=0;
#else
    return printf("type file\nbytes %llu\n",bytes)>=0;
#endif
usage:
    return workspace_error("file","expected new, details or rename with the required arguments");
}
