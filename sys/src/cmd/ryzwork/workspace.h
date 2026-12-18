/* SPDX-License-Identifier: GPL-3.0-only */
/* Workspaces contain data only. Never store a command, environment or grant. */
#ifndef RYZ_PLAN9
#include <dirent.h>
#include <stdlib.h>
#include <errno.h>
#endif
enum { WorkPath=1024, WorkRecord=1152 };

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
workspace_save(char *path,char *workflow,char *target)
{
    char cwd[WorkPath],record[WorkRecord];
    int fd,n,ok;

    if(!workspace_target(workflow) || !workspace_target(target))return 0;
#ifdef RYZ_PLAN9
    if(!getwd(cwd,sizeof cwd))return 0;
#else
    if(!getcwd(cwd,sizeof cwd))return 0;
#endif
    if(!workspace_path(cwd))return 0;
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
#else
    fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0600);
#endif
    if(fd<0)return 0;
    ok=write(fd,record,n)==n;
    if(close(fd)<0)ok=0;
    if(!ok)remove(path);
    return ok;
}

static int
workspace_read(char *path)
{
    int fd,n=0,k,i;
    char record[WorkRecord],*p,*field[4];
#ifndef RYZ_PLAN9
    struct stat st;
    fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd>=0 && (fstat(fd,&st) || !S_ISREG(st.st_mode))){close(fd);return 0;}
#else
    fd=open(path,OREAD);
#endif
    if(fd<0)return 0;
    while(n<WorkRecord){
        k=read(fd,record+n,WorkRecord-n);
        if(k<0){close(fd);return 0;}
        if(!k)break;
        n+=k;
    }
    close(fd);
    if(n==WorkRecord || !n || memchr(record,0,n))return 0;
    record[n]=0;
    p=record;
    for(i=0;i<4;i++){
        field[i]=p;
        p=strchr(p,'\n');
        if(!p)return 0;
        *p++=0;
    }
    if(*p || strcmp(field[0],"RW1") || !workspace_target(field[1]) ||
       !workspace_target(field[2]) || !workspace_path(field[3]))return 0;
    workprint("%s\n%s\n%s\n",field[1],field[2],field[3]);
    return 1;
}

/* Return -1 for regular image commands. Create-only saves preserve existing
 * contexts and exclude two concurrent writers using the same name. */
static int
workspace(int argc,char **argv)
{
    char *home,path[WorkPath+80];
    int list,save;
#ifdef RYZ_PLAN9
    int fd;
#else
    struct stat st;
#endif
    if(argc<2)return -1;
    list=!strcmp(argv[1],"list");
    save=!strcmp(argv[1],"save");
    if(!list && !save && strcmp(argv[1],"show"))return -1;
    if(argc!=(list?2:save?5:3) || (!list && !workspace_name(argv[2])))return 0;
    home=getenv("home");
    if(!home || !workspace_path(home))return 0;
    strcpy(path,home);
    strcat(path,"/.ryz-work");
#ifdef RYZ_PLAN9
    if(access(path,AEXIST)<0){
        fd=create(path,OREAD|OEXCL,DMDIR|0700);
        if(fd<0)return 0;
        close(fd);
    }
#else
    if(mkdir(path,0700) && errno!=EEXIST)return 0;
    if(lstat(path,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077))return 0;
#endif
    if(list)return workspace_list(path);
    strcat(path,"/");
    strcat(path,argv[2]);
    if(save)return workspace_save(path,argv[3],argv[4]);
    return workspace_read(path);
}
