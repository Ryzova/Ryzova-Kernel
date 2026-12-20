/* SPDX-License-Identifier: GPL-3.0-only */
/* Workspaces contain data only. Never store a command, environment or grant. */
#ifndef RYZ_PLAN9
#include <dirent.h>
#include <stdlib.h>
#include <errno.h>
#endif
enum { WorkPath=1024, WorkRecord=1152 };

/* Keep diagnostics out of the list and three-line show protocols. */
static int
workspace_error(char *subject,char *reason)
{
#ifdef RYZ_PLAN9
    sysfatal("%s: %s",subject,reason);
#else
    fprintf(stderr,"ryzwork: %s: %s\n",subject,reason);
    return 0;
#endif
}

static int
workspace_name(char *name)
{
    char *p;

    if(!*name || strlen(name)>48)return 0;
    for(p=name;*p;p++)
        if(!((*p>='A' && *p<='Z') || (*p>='a' && *p<='z') ||
             (*p>='0' && *p<='9') || *p=='_' || (*p=='-' && p!=name)))return 0;
    return 1;
}

static int
workspace_target(char *s)
{
    return !strcmp(s,"linux") || !strcmp(s,"windows") || !strcmp(s,"macos") || !strcmp(s,"native");
}

static int
workspace_path(char *s)
{
    unsigned char *p;
    if(*s!='/' || strlen(s)>=WorkPath)return 0;
    for(p=(unsigned char *)s;*p;p++)if(*p<32 || *p==127)return 0;
    return 1;
}

static int
workspace_list(char *dir)
{
#ifdef RYZ_PLAN9
    Dir *items;
    int fd,i,n;

    fd=open(dir,OREAD);
    if(fd<0)return 0;
    while((n=dirread(fd,&items))>0){
        for(i=0;i<n;i++)
            if(!(items[i].mode&DMDIR) && workspace_name(items[i].name))
                print("%s\n",items[i].name);
        free(items);
    }
    close(fd);
    return n==0;
#else
    DIR *dp;
    struct dirent *item;
    struct stat st;
    dp=opendir(dir);
    if(!dp)return 0;
    while((item=readdir(dp))!=NULL)
        if(workspace_name(item->d_name) && !fstatat(dirfd(dp),item->d_name,&st,AT_SYMLINK_NOFOLLOW)
           && S_ISREG(st.st_mode))puts(item->d_name);
    return closedir(dp)==0;
#endif
}

static int
workspace_save(char *path,char *name,char *workflow,char *target)
{
    char cwd[WorkPath],record[WorkRecord];
    int fd,n,ok;

    if(!workspace_target(workflow) || !workspace_target(target))
        return workspace_error(name,"invalid workflow or build target");
#ifdef RYZ_PLAN9
    if(!getwd(cwd,sizeof cwd))
#else
    if(!getcwd(cwd,sizeof cwd))
#endif
        return workspace_error(name,"cannot read current directory");
    if(!workspace_path(cwd))return workspace_error(name,"invalid workspace directory");
    strcpy(record,"RW1\n");
    strcat(record,workflow);
    strcat(record,"\n");
    strcat(record,target);
    strcat(record,"\n");
    strcat(record,cwd);
    strcat(record,"\n");
    n=strlen(record);
#ifdef RYZ_PLAN9
    fd=create(path,OWRITE|OEXCL,0600);
    if(fd<0 && access(path,AEXIST)==0)
#else
    fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
    if(fd<0 && errno==EEXIST)
#endif
        return workspace_error(name,"workspace already exists, choose a new name");
    if(fd<0)return workspace_error(name,"cannot create workspace in $home/.ryz-work");
    ok=write(fd,record,n)==n;
    if(close(fd)<0)ok=0;
    if(!ok){
        remove(path);
        return workspace_error(name,"cannot write workspace record");
    }
    return 1;
}

static int
workspace_read(char *path,char *name)
{
    int fd,n=0,k,i;
    char record[WorkRecord],*p,*field[4];
#ifndef RYZ_PLAN9
    struct stat st;
    fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd>=0 && (fstat(fd,&st) || !S_ISREG(st.st_mode))){
        close(fd);
        return workspace_error(name,"expected a regular workspace file");
    }
#else
    fd=open(path,OREAD);
#endif
    if(fd<0)return workspace_error(name,"cannot open workspace, check ryz work list and permissions");
    while(n<WorkRecord){
        k=read(fd,record+n,WorkRecord-n);
        if(k<0){close(fd);return workspace_error(name,"cannot read workspace record");}
        if(!k)break;
        n+=k;
    }
    close(fd);
    if(n==WorkRecord || !n || memchr(record,0,n))goto invalid;
    record[n]=0;
    p=record;
    for(i=0;i<4;i++){
        field[i]=p;
        p=strchr(p,'\n');
        if(!p)goto invalid;
        *p++=0;
    }
    if(*p || strcmp(field[0],"RW1") || !workspace_target(field[1]) ||
       !workspace_target(field[2]) || !workspace_path(field[3]))goto invalid;
    workprint("%s\n%s\n%s\n",field[1],field[2],field[3]);
    return 1;
invalid:
    return workspace_error(name,"invalid record, save a new workspace");
}

/* English copy requests are create-only. The native cp command can truncate
 * its destination, so acquire the new name exclusively before writing. */
static int
workspace_copy(char *src,char *dest)
{
    char buf[8192],path[WorkPath],*name;
    int in,out,isdir,regular,ok;
    long n,off,k;
#ifdef RYZ_PLAN9
    Dir *d;
#else
    struct stat st;
#endif

    if(strncmp(src,"./",2) || strncmp(dest,"./",2) ||
       !workspace_path(src+1) || !workspace_path(dest+1))
        return workspace_error("copy","expected relative file names");
#ifdef RYZ_PLAN9
    d=dirstat(dest);
    isdir=d && (d->mode&DMDIR);
    free(d);
#else
    isdir=lstat(dest,&st)==0 && S_ISDIR(st.st_mode);
#endif
    if(isdir){
        name=strrchr(src,'/')+1;
        if(!*name || strlen(dest)+strlen(name)+2>sizeof path)
            return workspace_error("copy","invalid destination path");
        strcpy(path,dest);
        strcat(path,"/");
        strcat(path,name);
        dest=path;
    }
#ifdef RYZ_PLAN9
    in=open(src,OREAD);
    d=in<0 ? nil : dirfstat(in);
    regular=d && !(d->mode&DMDIR);
    free(d);
#else
    in=open(src,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    regular=in>=0 && !fstat(in,&st) && S_ISREG(st.st_mode);
#endif
    if(!regular){
        if(in>=0)close(in);
        return workspace_error("copy","expected a readable source file");
    }
#ifdef RYZ_PLAN9
    out=create(dest,OWRITE|OEXCL,0600);
#else
    out=open(dest,O_WRONLY|O_CREAT|O_EXCL,0600);
#endif
    if(out<0){
        close(in);
        return workspace_error("copy","destination exists or cannot be created");
    }
    ok=1;
    while(ok && (n=read(in,buf,sizeof buf))>0){
        for(off=0;off<n;off+=k){
            k=write(out,buf+off,n-off);
            if(k<=0){ok=0;break;}
        }
    }
    close(in);
    if(close(out)<0 || n<0 || !ok){
        remove(dest);
        return workspace_error("copy","could not complete the file copy");
    }
    return 1;
}

#include "search.h"
#include "files.h"

/* Return -1 for regular image commands. Create-only saves preserve existing
 * contexts and exclude two concurrent writers using the same name. */
static int
workspace(int argc,char **argv)
{
    char *home,*subject,path[WorkPath+80];
    int list,save;
#ifdef RYZ_PLAN9
    int fd;
#else
    struct stat st;
#endif
    if(argc<2)return -1;
    if(!strcmp(argv[1],"file"))return workspace_file(argc,argv);
    if(!strcmp(argv[1],"search"))return workspace_search(argc,argv);
    if(!strcmp(argv[1],"copy-new")){
        if(argc!=4)return workspace_error("copy","expected source and destination");
        return workspace_copy(argv[2],argv[3]);
    }
    list=!strcmp(argv[1],"list");
    save=!strcmp(argv[1],"save");
    if(!list && !save && strcmp(argv[1],"show"))return -1;
    if(argc!=(list?2:save?5:3))return workspace_error(argv[1],"wrong workspace argument count");
    subject=list?"cannot list workspaces":argv[2];
    if(!list && !workspace_name(subject)){
        /* Suppress unbounded or non-printable input in terminal messages. */
        if(!*subject || strlen(subject)>48 || strspn(subject,
           "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./-")!=strlen(subject))
            subject="ryz work";
        return workspace_error(subject,"invalid workspace name, use 1-48 letters, digits, _ or a non-leading -");
    }
    home=getenv("home");
    if(!home || !workspace_path(home))return workspace_error(subject,"expected an absolute $home directory");
    strcpy(path,home);
    strcat(path,"/.ryz-work");
#ifdef RYZ_PLAN9
    if(access(path,AEXIST)<0){
        fd=create(path,OREAD|OEXCL,DMDIR|0700);
        if(fd<0)goto store_error;
        close(fd);
    }
#else
    if(mkdir(path,0700) && errno!=EEXIST)goto store_error;
    if(lstat(path,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077))goto store_error;
#endif
    if(list){
        if(!workspace_list(path))goto store_error;
        return 1;
    }
    strcat(path,"/");
    strcat(path,argv[2]);
    if(save)return workspace_save(path,argv[2],argv[3],argv[4]);
    return workspace_read(path,argv[2]);
store_error:
    return workspace_error(subject,"check $home/.ryz-work and its permissions");
}
