/* SPDX-License-Identifier: GPL-3.0-only */
#include <u.h>
#include <libc.h>
#include "bundle.h"

/* A 9P walk starts at the child's current directory. Discard its mount
 * table before walking any descendant, including binds on the same device.
 * Never rebind /mnt or change the caller's cwd or grant namespace. */
static int
ordinary(Dir *d, Dir *root, int directory)
{
    return d != nil && d->type == root->type && d->dev == root->dev &&
        (d->qid.type & ~QTTMP) == (directory ? QTDIR : QTFILE) &&
        (d->mode & ~(0777UL|DMTMP)) == (directory ? DMDIR : 0) &&
        d->length >= 0;
}

static int
regular(char *name, Dir *root)
{
    Dir *d;
    int fd, ok;

    fd = open(name, OREAD);
    if(fd < 0)
        return -1;
    d = dirfstat(fd);
    ok = ordinary(d, root, 0);
    free(d);
    if(!ok){
        close(fd);
        return -1;
    }
    return fd;
}

static char *
select_image(char *path, int slot, Dir *root)
{
    Dir *d;
    char *data, name[NameLimit+1];
    const char *error;
    int fd, ok;
    long bytes, n;

    if(chdir(path)<0 || rfork(RFCNAMEG|RFNOMNT)<0)
        return "cannot isolate bundle directory";
    d = dirstat(".");
    ok = ordinary(d, root, 1) && d->qid.path == root->qid.path;
    free(d);
    if(!ok)
        return "bundle directory changed or mounted";
    if(chdir("Contents")<0)
        return "cannot open bundle Contents";
    data = malloc(PlistLimit+1);
    if(!data)
        return "cannot allocate plist buffer";
    fd = regular("Info.plist", root);
    if(fd<0)
        return "cannot open regular Info.plist";
    bytes = 0;
    while(bytes<=PlistLimit && (n=read(fd, data+bytes, PlistLimit+1-bytes))>0)
        bytes += n;
    close(fd);
    if(n<0)
        return "cannot read Info.plist";
    error = mac_bundle_name(data, bytes, name);
    free(data);
    if(error)
        return (char*)error;
    if(chdir("MacOS")<0)
        return "cannot open Contents/MacOS";
    fd = regular(name, root);
    if(fd<0)
        return "cannot open regular bundle executable";
    ok = dup(fd, slot);
    close(fd);
    if(ok<0)
        return "cannot retain bundle executable";
    return nil;
}

void
mac_bundle_select(char *path, int fd, Dir *root)
{
    int n, pid;
    Waitmsg *w;

    n = strlen(path);
    while(n>0 && path[n-1]=='/')
        n--;
    if(n<4 || memcmp(path+n-4, ".app", 4) || !ordinary(root, root, 1))
        sysfatal("expected a Mach-O file or .app directory");

    /* Share the descriptor table for the handoff. The runner is
     * single-threaded and has no other children at image admission. */
    pid = rfork(RFPROC);
    if(pid<0)
        sysfatal("start bundle resolver: %r");
    if(pid==0)
        _exits(select_image(path, fd, root));
    w = wait();
    if(w==nil || w->pid!=pid)
        sysfatal("wait for bundle resolver: %r");
    if(w->msg[0])
        sysfatal("bundle: %s", w->msg);
    free(w);
}
