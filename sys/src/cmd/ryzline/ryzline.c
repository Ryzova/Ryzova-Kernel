/* SPDX-License-Identifier: GPL-3.0-only */
#include <u.h>
#include <libc.h>
#include "editline.h"
#include "completion.h"

static EditHistory hist;
static Editline line;
static EditPaste paste;
static EditMatch match;
static int ctl = -1;

static void
restore(void)
{
	if(ctl >= 0){
		fprint(2,"\033[?2004l");
		if(write(ctl,"rawoff",6) != 6)
			fprint(2,"ryzline: could not restore console mode\n");
		close(ctl);
		ctl = -1;
	}
}

static int
getkey(void)
{
	char b[UTFmax];
	int i;
	Rune r;

	for(i=0; i<UTFmax;){
		if(read(0,b+i,1) != 1)
			exits("input");
		if(fullrune(b,++i)){
			if(chartorune(&r,b) == 1 && r == Runeerror)
				exits("invalid utf");
			return r;
		}
	}
	exits("utf");
	return 0;
}

static int
key(void)
{
	int k, s[16], i;

	k = getkey();
	if(k != 27)
		return k;
	k = getkey();
	if(k != '[' && k != 'O')
		return 0;
	for(i=0;i<16;i++){
		k = s[i] = getkey();
		if(k >= 64 && k <= 126)
			return editsequence(s,i+1);
	}
	exits("sequence");
	return 0;
}

/* Keep only a small sorted preview. Every match still contributes to
 * the common suffix, even if it falls outside the preview. */
static char hints[TabHints][TabNameLen+2];
static int nhints, more;

static void
hint(char *name, int directory)
{
	int i;

	if(strlen(name)>TabNameLen){
		more = 1;
		return;
	}
	for(i=0; i<nhints && strcmp(hints[i],name)<0; i++)
		;
	if(nhints==TabHints)
		more = 1;
	else
		nhints++;
	if(i==TabHints)
		return;
	if(i+1<nhints)
		memmove(hints[i+1],hints[i],(nhints-i-1)*sizeof hints[0]);
	strcpy(hints[i],name);
	if(directory)
		strcat(hints[i],"/");
}

static void
candidate(int start, char *name, int directory)
{
	static int buf[1024];
	int n, safe;
	char *s;
	Rune r;

	safe = 1;
	for(s=name,n=0; *s && n<nelem(buf); n++){
		s += chartorune(&r,s);
		if(r<32 || (r>=127 && r<=159))
			return;
		if(!editwordrune(r))
			safe = 0;
		buf[n] = r;
	}
	if(*s || (directory && n==nelem(buf)))
		return;
	if(directory)
		buf[n++] = '/';
	if(editcandidate(&match,&line,start,buf,n) && safe)
		hint(name,directory);
}

static void
keywords(int start, char *words, int fold)
{
	char word[TabNameLen+1];
	int i, c;

	while(words && *words){
		for(i=0; *words && *words!=' '; words++){
			if(i==TabNameLen)
				return;
			word[i] = *words;
			if(fold && start+i<line.cursor){
				c = line.rune[start+i];
				if(c>='A' && c<='Z' && c+'a'-'A'==*words)
					word[i] = c;
			}
			i++;
		}
		word[i] = 0;
		candidate(start,word,0);
		if(*words)
			words++;
	}
}

static void
complete(void)
{
	static char *cmd[] = {"ryz","exit","pwd","cd","ls",nil};
	/* Keep "ryz wor" + Tab expanding to the established workflow command. */
	static char *sub[] = {"start","stop","status","shell","build","env","workflow","target","service","network","run","test","debug","app","gui","open","plan","proc","inspect","deps","script","cmd",nil};
	static char dir[1024*UTFmax+1];
	int i, j, n, fd, start;
	char **list;
	Dir *d;
	Rune r;
	int source, directory, workspace, english;
	char *options, *home, *workflow;

	match.found = nhints = more = 0;
	if(line.cursor<line.length && line.rune[line.cursor]!=' ')
		return;
	for(i=0; i<line.cursor; i++)
		if(line.rune[i]=='\'' || line.rune[i]=='"' || line.rune[i]=='\\')
			return;
	while(i && line.rune[i-1]!=' ') i--;
	start = line.cursor;
	while(start>i && line.rune[start-1]!='/') start--;
	source = tabcontext(&line,i,&options,&english);
	keywords(i,options,english);
	if((source==TabCommand || source==TabExplain) && start==i){
		/* Preserve the established "explain l" shortcut for last error. */
		if(source==TabExplain && line.cursor==i+1 && (line.rune[i]=='l' || line.rune[i]=='L')){
			keywords(i,"last",1);
			goto finish;
		}
		workflow = getenv("ryzworkflow");
		keywords(i,"create go find show help list save switch use set where read rename copy",1);
		/* Preserve the T5 "co" shortcut for copy. */
		if(line.cursor!=i+2 || (line.rune[i]!='c' && line.rune[i]!='C')
		|| (line.rune[i+1]!='o' && line.rune[i+1]!='O'))
			keywords(i,"count",1);
		keywords(i,source==TabExplain ? "last" : "how explain",1);
		if(workflow && !strcmp(workflow,"windows"))
			keywords(i,source==TabExplain ? "ryz cd dir type mkdir echo" : "ryz exit cd dir type mkdir echo",0);
		else if(workflow && !strcmp(workflow,"native"))
			keywords(i,source==TabExplain ? "ryz" : "ryz exit",0);
		else{
			for(list=cmd; *list; list++)
				if(source!=TabExplain || strcmp(*list,"exit"))
					candidate(i,*list,0);
			if(workflow && (!strcmp(workflow,"linux") || !strcmp(workflow,"macos")))
				keywords(i,"cat cp mkdir echo export",0);
		}
		free(workflow);
	}else if(source==TabRyz || source==TabHelp){
		for(list=sub; *list; list++)
			candidate(i,*list,0);
		keywords(i,"help git pkg vault control recovery hw hardware storage resource system",0);
		/* Only the three-letter prefix "wor" needs a tie-break. */
		if(source==TabHelp || line.cursor-i!=3 || line.rune[i]!='w'
		|| line.rune[i+1]!='o' || line.rune[i+2]!='r')
			candidate(i,"work",0);
	}else if(source!=TabNone){
		workspace = source==TabName || source==TabWork || source==TabWorkPreview;
		if(workspace){
			if(source==TabWork)
				for(list=workverbs; *list; list++)
					candidate(i,*list,0);
			if(source==TabWorkPreview)
				keywords(i,"list save show use",0);
			home = getenv("home");
			if(!home || home[0]!='/' || strlen(home)>=1024){
				free(home);
				goto finish;
			}
			strcpy(dir,home);
			strcat(dir,"/.ryz-work");
			free(home);
			start = i;
		}else{
			for(j=0; i<start; i++){
				r = line.rune[i];
				j += runetochar(dir+j,&r);
			}
			dir[j]=0;
		}
		fd = open(*dir ? dir : ".",OREAD);
		if(fd<0)
			goto finish;
		while((n=dirread(fd,&d))>0){
			for(i=0; i<n; i++){
				directory = (d[i].mode & DMDIR) != 0;
				if(workspace && (directory || !workname(d[i].name,source!=TabName)))
					continue;
				if(source==TabDir && !directory)
					continue;
				candidate(start,d[i].name,directory);
			}
			free(d);
		}
		close(fd);
		if(n<0) return;
	}
finish:
	editcomplete(&match,&line);
	if(nhints>1 || (more && nhints)){
		fprint(2,"\r\n");
		for(i=0; i<nhints; i++)
			fprint(2,"%s%s",i ? "  " : "",hints[i]);
		fprint(2,"%s\r\n",more ? "  ..." : "");
	}
}

static void
emit(int fd, Editline *l)
{
	int i;
	for(i=0;i<l->length;i++)
		fprint(fd,"%C",l->rune[i]);
}

static int
console(int fd)
{
	char path[128];
	return fd2path(fd,path,sizeof path)>=0 && strcmp(path,"/dev/cons")==0;
}

void
main(int argc, char **argv)
{
	int i,k,a,overflow;
	Rune r;
	char *s;

	if(!console(0) || !console(2))
		sysfatal("console required");
	for(i=1;i<argc;i++){
		for(s=argv[i];*s;){
			s += chartorune(&r,s);
			editinsert(&line,r);
		}
		editremember(&hist,&line);
		line.cursor=line.length=0;
	}
	ctl=open("/dev/consctl",OWRITE);
	if(ctl<0 || write(ctl,"rawon",5)!=5)
		sysfatal("raw console: %r");
	atexit(restore);
	fprint(2,"\033[?2004h");
	overflow=0;
	for(;;){
		fprint(2,"\r\033[2Kryz> ");
		emit(2,&line);
		if(line.cursor<line.length)
			fprint(2,"\033[%dD",line.length-line.cursor);
		do{
			k=key();
			a=editpaste(&paste,k);
			if(a==PastePreview && line.length){
				paste.state=PasteIdle;
				a=PasteReject;
			}
			if(a==PastePreview){
				fprint(2,"\r\n");
				emit(2,&paste.text);
				fprint(2,"\r\nRun pasted commands? [y/N] ");
			}
		}while(a==PasteHeld || a==PastePreview);
		if(overflow){
			if(a==PastePass && k==3){
				editkey(&hist,&line,k);
				overflow=0;
			}else if(a==PastePass && (k=='\r' || k=='\n'))
				fprint(2,"\r\nCommand too long. Press Ctrl+C to clear.\r\n");
			continue;
		}
		if(a==PastePass && line.length==nelem(line.rune)
		&& k>=32 && k<=0x10ffff && !(k>=127 && k<=159)){
			overflow=1;
			fprint(2,"\r\nCommand too long. Press Ctrl+C to clear.\r\n");
			continue;
		}
		if(a==PasteApproved){
			if(line.length==0){
				line=paste.text;
				break;
			}
			fprint(2,"\r\nClear draft before paste\r\n");
		}else if(a==PasteReject)
			fprint(2,"\r\nCancelled\r\n");
		else if(k==4 && line.length==0)
			exits(nil);
		else if(k=='\r' || k=='\n')
			break;
		else if(k==12)
			fprint(2,"\033[2J\033[H");
		else if(k=='\t')
			complete();
		else
			editkey(&hist,&line,k);
	}
	restore();
	fprint(2,"\r\n");
	emit(1,&line);
	print("\nRYZ_LINE\n");
	exits(nil);
}
