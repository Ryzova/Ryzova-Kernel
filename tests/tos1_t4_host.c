/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux bindings for the unmodified ryzline event loop. Feed keys over
 * stdin, keep the console on stderr and the rc submission on stdout. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <fcntl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wchar.h>

typedef int Rune;
typedef struct Dir Dir;
struct Dir {
	char name[256];
	int mode;
};

enum { UTFmax=4, Runeerror=0xfffd, DMDIR=1, OREAD=O_RDONLY, OWRITE=O_WRONLY };
#define nil NULL
#define nelem(a) ((int)(sizeof(a)/sizeof(*(a))))
#define fprint dprintf
#define print printf
#define exits(s) exit((s) != NULL)
#define sysfatal(s) do {fputs(s, stderr); exit(1);} while(0)
#define fd2path(fd,path,n) ((void)(fd), snprintf(path,n,"/dev/cons"))

static int
fullrune(char *s, int n)
{
	mbstate_t state = {0};
	return mbrtowc(NULL, s, n, &state) != (size_t)-2;
}

static int
chartorune(Rune *r, char *s)
{
	int n = mbtowc(r, s, UTFmax);
	if(n > 0)
		return n;
	*r = Runeerror;
	return 1;
}

static int
runetochar(char *s, Rune *r)
{
	return wctomb(s, *r);
}

static int
hostopen(char *s, int flags)
{
	if(strcmp(s, "/dev/consctl")==0 && flags==OWRITE)
		return open("/dev/null", O_WRONLY);
	return open(s, flags | O_DIRECTORY);
}

static int
dirread(int fd, Dir **out)
{
	struct dirent *entry;
	struct stat st;
	Dir *items = NULL;
	int n = 0;
	DIR *dir = fdopendir(dup(fd));
	if(!dir)
		return -1;
	while((entry = readdir(dir)) != NULL){
		if(!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
			continue;
		if(fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW))
			continue;
		items = realloc(items, (n+1)*sizeof(Dir));
		if(!items)
			abort();
		strcpy(items[n].name, entry->d_name);
		items[n++].mode = S_ISDIR(st.st_mode) ? DMDIR : 0;
	}
	closedir(dir);
	*out = items;
	return n;
}

static inline char *
hostenv(char *name)
{
	char *value = getenv(name);
	return value ? strdup(value) : NULL;
}

#define getenv hostenv
#define open hostopen
#define main ryzmain
#include "../sys/src/cmd/ryzline/ryzline.c"
#undef main

int
main(int argc, char **argv)
{
	if(!setlocale(LC_CTYPE,"C.UTF-8"))
		return 2;
	ryzmain(argc, argv);
	return 0;
}
