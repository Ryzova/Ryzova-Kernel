/* SPDX-License-Identifier: GPL-3.0-only */
/* Private registry in a trusted lab working directory. All cooperating
 * readers, writers and live H4 sessions take the same non-blocking lock. */
#ifdef H4_NATIVE
#include <u.h>
#include <libc.h>
#else
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "h4.h"

#define Root "h4-registry"
#define Stage ".pending"

static int guard = -1;

static int
readfile(int fd, char *buf, int installed)
{
	int n, got;
#ifdef H4_NATIVE
	Dir *d;

	d = dirfstat(fd);
	if(!d || (d->mode & DMDIR) ||
	   (installed && (d->mode != 0600 || strcmp(d->uid, getuser())))){
		free(d);
		close(fd);
		return -1;
	}
	free(d);
#else
	struct stat st;

	if(fstat(fd, &st) || !S_ISREG(st.st_mode) ||
	   (installed && (st.st_uid != geteuid() || (st.st_mode & 07777) != 0600 ||
	    st.st_nlink != 1))){
		close(fd);
		return -1;
	}
#endif
	got = 0;
	for(n = 0; n <= H4Bytes; n += got){
		got = read(fd, buf+n, H4Bytes+1-n);
		if(got <= 0)
			break;
	}
	if(close(fd) || got < 0 || n > H4Bytes)
		return -1;
	return n;
}

int
h4read(char *path, char *buf)
{
	int fd;

#ifdef H4_NATIVE
	fd = open(path, OREAD|OCEXEC);
#else
	fd = open(path, O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
#endif
	return fd < 0 ? -1 : readfile(fd, buf, 0);
}

static int
entry(H4Registry *r, char *name)
{
	H4Package p;
	char data[H4Bytes+1];
	int fd, n;
#ifdef H4_NATIVE
	char path[96];
#endif

	if(strlen(name) >= H4Token || *name < 'a' || *name > 'z')
		return 0;
#ifdef H4_NATIVE
	snprint(path, sizeof path, Root "/%s", name);
	fd = open(path, OREAD|OCEXEC);
#else
	fd = openat(guard, name, O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
#endif
	if(fd < 0)
		return 0;
	n = readfile(fd, data, 1);
	return h4parse(&p, data, n) && !strcmp(p.token, name) && h4add(r, &p);
}

int
h4init(void)
{
#ifdef H4_NATIVE
	int fd;

	fd = create(Root, OREAD|OEXCL, DMDIR|0700);
	return fd >= 0 && close(fd) == 0;
#else
	return mkdir(Root, 0700) == 0;
#endif
}

int
h4unlock(void)
{
	int fd;

	fd = guard;
	guard = -1;
	return fd >= 0 && close(fd) == 0;
}

#ifdef H4_NATIVE
static int
load(H4Registry *r)
{
	Dir *d;
	int i, n, fd, ok;

	fd = open(Root, OREAD|OCEXEC);
	if(fd < 0)
		return 0;
	ok = 1;
	while((n = dirread(fd, &d)) > 0){
		for(i = 0; i < n; i++){
			if(!strcmp(d[i].name, ".lock"))
				continue;
			if(!entry(r, d[i].name)){
				ok = 0;
				break;
			}
		}
		free(d);
		if(!ok)
			break;
	}
	return close(fd) == 0 && ok && n == 0;
}

static int
acquire(void)
{
	Dir *d;
	int ok;

	d = dirstat(Root);
	if(!d)
		return 0;
	ok = d->mode == (DMDIR|0700) && !strcmp(d->uid, getuser());
	free(d);
	if(!ok)
		return 0;
	guard = create(Root "/.lock", OWRITE|OEXCL|ORCLOSE|OCEXEC, 0600);
	return guard >= 0;
}
#else
static int
load(H4Registry *r)
{
	DIR *dir;
	struct dirent *d;
	int fd, ok;

	fd = dup(guard);
	if(fd < 0)
		return 0;
	dir = fdopendir(fd);
	if(!dir){
		close(fd);
		return 0;
	}
	ok = 1;
	for(;;){
		errno = 0;
		d = readdir(dir);
		if(!d){
			ok = errno == 0;
			break;
		}
		if(!strcmp(d->d_name, ".") || !strcmp(d->d_name, ".."))
			continue;
		if(!entry(r, d->d_name)){
			ok = 0;
			break;
		}
	}
	return closedir(dir) == 0 && ok;
}

static int
acquire(void)
{
	struct stat st;
	int fd;

	fd = open(Root, O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
	if(fd < 0)
		return 0;
	if(fstat(fd, &st) || st.st_uid != geteuid() || (st.st_mode & 07777) != 0700 ||
	   flock(fd, LOCK_EX|LOCK_NB)){
		close(fd);
		return 0;
	}
	guard = fd;
	return 1;
}
#endif

int
h4lock(H4Registry *r)
{
	if(guard >= 0 || !acquire())
		return 0;
	r->count = 0;
	if(load(r))
		return 1;
	r->count = 0;
	h4unlock();
	return 0;
}

/* Publish only validated bytes. A staging failure never replaces a package.
 * A leftover stage blocks discovery until the operator inspects the store. */
int
h4publish(H4Package *p, char *data, int n)
{
	int fd, ok;
#ifdef H4_NATIVE
	Dir change;
#endif

	if(guard < 0 || n < 1 || n > H4Bytes)
		return 0;
#ifdef H4_NATIVE
	fd = create(Root "/" Stage, OWRITE|OEXCL|OCEXEC, 0600);
#else
	fd = openat(guard, Stage, O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC, 0600);
#endif
	if(fd < 0)
		return 0;
	ok = write(fd, data, n) == n;
#ifndef H4_NATIVE
	if(fchmod(fd, 0600) || fsync(fd))
		ok = 0;
#endif
	if(close(fd))
		ok = 0;
#ifdef H4_NATIVE
	nulldir(&change);
	change.name = p->token;
	/* Native wstat may return a positive byte count on success. */
	if(ok && dirwstat(Root "/" Stage, &change) >= 0)
		return 1;
	remove(Root "/" Stage);
#else
	if(ok && renameat2(guard, Stage, guard, p->token, RENAME_NOREPLACE) == 0)
		return 1;
	unlinkat(guard, Stage, 0);
#endif
	return 0;
}

int
h4remove(H4Package *p)
{
#ifdef H4_NATIVE
	char path[96];

	snprint(path, sizeof path, Root "/%s", p->token);
	return guard >= 0 && remove(path) == 0;
#else
	return guard >= 0 && unlinkat(guard, p->token, 0) == 0;
#endif
}
