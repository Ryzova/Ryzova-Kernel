/* SPDX-License-Identifier: GPL-3.0-only */
/* Choose a single data source for the word at the cursor. No command execution. */
enum {
	TabNone, TabCommand, TabExplain, TabRyz, TabHelp, TabWork, TabWorkPreview,
	TabName, TabFile, TabDir,
	TabHints = 6, TabNameLen = 48
};

static char *workverbs[] = {"list", "probe", "run", "save", "show", "use", nil};
static char *profiles = "linux macintosh macos native windows";
#define CHAINVERBS "copy count create find go help list read rename save set show switch use where"

static int
workname(char *s, int shortform)
{
	char **v, *p;

	if(!*s || *s=='-' || strlen(s)>TabNameLen)
		return 0;
	for(p=s; *p; p++)
		if(!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') ||
		   (*p>='0' && *p<='9') || *p=='_' || *p=='-'))
			return 0;
	if(shortform)
		for(v=workverbs; *v; v++)
			if(strcmp(*v,s)==0)
				return 0;
	return 1;
}

/* Both "switch to" and "ryz work use" take NAME [using WF] [for TARGET]. */
static int
restorewords(int n, char **w, char **options)
{
	if(n==0)
		return TabName;
	if(n==1)
		*options = "for using";
	else if(n==2 && (!strcmp(w[1],"using") || !strcmp(w[1],"for")))
		*options = profiles;
	else if(n==3 && !strcmp(w[1],"using"))
		*options = "for";
	else if(n==4 && !strcmp(w[1],"using") && !strcmp(w[3],"for"))
		*options = profiles;
	return TabNone;
}

static int
searchdigits(char *s)
{
	return *s && strspn(s,"0123456789")==strlen(s);
}

/* The caller handles the singular "find file" separately. Search terms
 * refer to basenames at any depth, so never fill them with local paths. */
static char*
searchwords(int n, char **w, int more)
{
	int p, files;

	p = 1;
	if(!strcmp(w[0],"show")){
		if(p<n && searchdigits(w[p])) p++;
		if(p==n) return "largest";
		if(strcmp(w[p++],"largest")) return nil;
		if(p==n) return "files";
	}else if(p==n)
		return "files folders";
	files = !strcmp(w[p],"files");
	if(!files && strcmp(w[p],"folders")) return nil;
	p++;
	if(p==n){
		if(more) return files ? "and ending larger named smaller starting" : "and ending named starting";
		return files ? "ending larger named smaller starting" : "ending named starting";
	}
	if(!strcmp(w[p],"starting") || !strcmp(w[p],"ending")){
		if(++p==n) return "with";
		if(strcmp(w[p],"with")) return nil;
	}else if(strcmp(w[p],"named"))
		goto size;
	if(++p==n) return nil;
	if(++p==n) return files || more ? "and" : nil;
	if(!files) return nil;
	if(strcmp(w[p++],"and")) return nil;
	if(p==n) return "larger smaller";
size:
	if(!files || (strcmp(w[p],"larger") && strcmp(w[p],"smaller"))) return nil;
	if(++p==n) return "than";
	if(strcmp(w[p],"than") || p+1>=n) return nil;
	if(p+2==n && searchdigits(w[p+1]))
		return more ? "and bytes kb mb gb kib mib gib" : "bytes kb mb gb kib mib gib";
	if(more && (p+2==n || p+3==n)) return "and";
	return nil;
}

/* Keep Tab on the last English step. The translator still validates all
 * operands. In particular, a path or a search term can itself be "and". */
static int
chainverb(char *word)
{
	char *p;
	int n;

	n = strlen(word);
	for(p=CHAINVERBS; p; p=strchr(p,' ')){
		if(*p==' ') p++;
		if(!strncmp(p,word,n) && (!p[n] || p[n]==' ')) return 1;
	}
	return 0;
}

static int
searchstep(int n, char **w)
{
	return !strcmp(w[0],"count")
	|| (n>=2 && !strcmp(w[0],"find") && (!strcmp(w[1],"files") || !strcmp(w[1],"folders")))
	|| (n>=2 && !strcmp(w[0],"show") && (searchdigits(w[1]) || !strcmp(w[1],"largest")));
}

static int
canjoin(int n, char **w)
{
	char *v, *s;

	if(n<2 || !chainverb(w[0])) return 0;
	v = w[0];
	if(searchstep(n,w)){
		s = searchwords(n,w,1);
		return s && !strncmp(s,"and",3);
	}
	if(!strcmp(v,"go") && !strcmp(w[1],"there")) return n==2;
	if(!strcmp(v,"help") || !strcmp(v,"list")) return n==2;
	if(!strcmp(v,"copy"))
		return (n==4 && !strcmp(w[2],"to"))
		|| (n==5 && !strcmp(w[1],"file") && !strcmp(w[3],"to"));
	if(!strcmp(v,"create") && !strcmp(w[1],"file"))
		return n==3 || (n==6 && !strcmp(w[3],"with") && !strcmp(w[4],"text"));
	if(!strcmp(v,"rename")) return n==5 && !strcmp(w[3],"to");
	if(!strcmp(v,"set")) return n==5 && !strcmp(w[1],"build");
	if(!strcmp(v,"switch")) return n==3 || n==5 || n==7;
	if(!strcmp(v,"show") && (!strcmp(w[1],"my") || !strcmp(w[1],"details"))) return n==4;
	return n==3;
}

/* Offer only the words of fixed questions, never local file names. */
static char*
questionwords(int n, char **w)
{
	char *v;

	if(n==1)
		return "can do";
	if(strcmp(w[1],"do") && strcmp(w[1],"can"))
		return nil;
	if(n==2)
		return "I";
	if(strcmp(w[2],"i"))
		return nil;
	if(n==3)
		return "chain change copy count create explain find list read rename save see switch";
	v = w[3];
	if(n==4){
		if(!strcmp(v,"chain")) return "commands";
		if(!strcmp(v,"change")) return "folders the";
		if(!strcmp(v,"list")) return "files workspaces";
		if(!strcmp(v,"count")) return "files folders";
		if(!strcmp(v,"find")) return "a files folders large the";
		if(!strcmp(v,"switch")) return "workspaces";
		if(!strcmp(v,"see")) return "available file";
		if(!strcmp(v,"rename")) return "a";
		if(!strcmp(v,"copy") || !strcmp(v,"create") || !strcmp(v,"read")
		|| !strcmp(v,"save") || !strcmp(v,"explain"))
			return "a";
	}else if(n==5){
		if(!strcmp(v,"change") && !strcmp(w[4],"the")) return "build workflow";
		if(!strcmp(v,"see") && !strcmp(w[4],"available")) return "tools";
		if(!strcmp(v,"see") && !strcmp(w[4],"file")) return "details";
		if(!strcmp(v,"find")){
			if(!strcmp(w[4],"large")) return "files";
			if(!strcmp(w[4],"files")) return "by";
			if(!strcmp(w[4],"the")) return "largest";
		}
		if(!strcmp(w[4],"a")){
			if(!strcmp(v,"copy") || !strcmp(v,"read") || !strcmp(v,"find")) return "file";
			if(!strcmp(v,"create") || !strcmp(v,"rename")) return "file folder";
			if(!strcmp(v,"save")) return "workspace";
			if(!strcmp(v,"explain")) return "command";
		}
	}else if(n==6){
		if(!strcmp(v,"change") && !strcmp(w[4],"the") && !strcmp(w[5],"build")) return "target";
		if(!strcmp(v,"find") && !strcmp(w[4],"files") && !strcmp(w[5],"by")) return "name";
		if(!strcmp(v,"find") && !strcmp(w[4],"the") && !strcmp(w[5],"largest")) return "files";
	}
	return nil;
}

/* Previous tokens are compared as words. Names and paths are matched
 * separately against the original runes, preserving their case. */
static int
tabcontext(Editline *l, int start, char **options, int *english)
{
	static char *next[][2] = {
		{"create", "file folder"}, {"rename", "file folder"}, {"go", "to"},
		{"read", "file"}, {"help", "chains commands files questions search workspaces"}, {"list", "workspaces"},
		{"save", "workspace"}, {"show", "all available details largest my workspace"},
		{"switch", "to"}, {"set", "build"}, {"where", "am"},
	};
	char text[nelem(l->rune)+1], *words[8*16], **w, *cmd, *arg, *s;
	int i, n, c, preview, steps, created, moved;

	*options = nil;
	*english = 0;
	n = 0;
	for(i=0; i<start; i++){
		c = l->rune[i];
		if(c==' '){
			text[i] = 0;
			continue;
		}
		if(i==0 || !text[i-1]){
			if(n==nelem(words))
				return !strcmp(words[0],"how") ? TabNone : TabFile;
			words[n++] = text+i;
		}
		if(c>='A' && c<='Z')
			c += 'a'-'A';
		text[i] = c<128 ? c : '?';
	}
	if(n==0)
		return TabCommand;
	w = words;
	if(!strcmp(w[0],"how")){
		*english = 1;
		*options = questionwords(n,w);
		return TabNone;
	}
	preview = !strcmp(w[0],"explain");
	if(preview){
		if(n==1)
			return TabExplain;
		if(!strcmp(w[1],"last")){
			*english = 1;
			if(n==2) *options = "error";
			return TabNone;
		}
		w++;
		n--;
	}
	steps = 1;
	created = moved = 0;
	for(i=2; i<n; i++){
		if(strcmp(w[i],"and") || !canjoin(i,w)) continue;
		if(i+1==n){
			s = searchstep(i,w) ? searchwords(n,w,0) : nil;
			*english = 1;
			if(steps==8) *options = s;
			else *options = s ? "larger smaller " CHAINVERBS : CHAINVERBS;
			return TabNone;
		}
		if(!chainverb(w[i+1])) continue;
		if(++steps>8) return TabNone;
		created = !strcmp(w[0],"create") && !strcmp(w[1],"folder");
		if(!strcmp(w[0],"go") || !strcmp(w[0],"switch")) moved = 1;
		w += i+1;
		n -= i+1;
		i = 1;
	}
	cmd = w[0];
	if(!strcmp(cmd,"ryz")){
		if(n==1){
			if(!preview) return TabRyz;
			*options = "target work workflow";
			return TabNone;
		}
		arg = w[1];
		if(!strcmp(arg,"work")){
			if(n==2)
				return preview ? TabWorkPreview : TabWork;
			if(!strcmp(w[2],"use"))
				return restorewords(n-3,w+3,options);
			if(!preview && !strcmp(w[2],"run"))
				return n==3 ? TabName : TabFile;
			if(n==3 && !strcmp(w[2],"show"))
				return TabName;
			return TabNone;
		}
		if(preview && strcmp(arg,"target") && strcmp(arg,"workflow"))
			return TabNone;
		if(!strcmp(arg,"proc")){
			if(n==2){
				*options = "capacity err forget hold list out parallel pause resume start status stop wait";
				return TabNone;
			}
			if(!strcmp(w[2],"parallel") && (n==3 || !strcmp(w[n-1],"::")))
				return TabFile;
			if(n==3 && (!strcmp(w[2],"start") || !strcmp(w[2],"hold")))
				return TabFile;
			return TabNone;
		}
		if(!strcmp(arg,"env")){
			if(n==2)
				*options = "linux macintosh macos native trans windows";
			else if(n<=4 && !strcmp(w[2],"trans"))
				*options = "linux macintosh macos windows";
			return TabNone;
		}
		if(n==2 && !strcmp(arg,"help"))
			return TabHelp;
		if(n==2 && (!strcmp(arg,"workflow") || !strcmp(arg,"target"))){
			*options = profiles;
			return TabNone;
		}
		return TabFile;
	}
	*english = 1;
	if(searchstep(n,w)){
		/* After a folder filter, require a whole "and" before offering
		 * verbs. File-only size filters must never appear here. */
		*options = searchwords(n,w,steps<8 && !(n>2 && !strcmp(w[1],"folders")));
		return TabNone;
	}
	if(steps<8 && start<l->cursor && (l->rune[start]=='a' || l->rune[start]=='A') && canjoin(n,w)){
		*options = "and";
		return TabNone;
	}
	if(created && n==1 && !strcmp(cmd,"go") && l->cursor>=start+2
	&& (l->rune[start+1]=='h' || l->rune[start+1]=='H')){
		*options = "there";
		return TabNone;
	}
	if(!strcmp(cmd,"find") && n==1){
		/* Keep "find f" completing to "find file". */
		if(l->cursor==start+1 && (l->rune[start]=='f' || l->rune[start]=='F'))
			*options = "file";
		else
			*options = "file files folders";
		return TabNone;
	}
	if(n==1){
		for(i=0; i<nelem(next); i++)
			if(!strcmp(cmd,next[i][0])){
				*options = next[i][1];
				return TabNone;
			}
		if(!strcmp(cmd,"use")){
			*options = profiles;
			return TabNone;
		}
		if(!strcmp(cmd,"cd"))
			return TabDir;
		if(!strcmp(cmd,"copy")) *options = "file";
		return moved ? TabNone : TabFile;
	}
	arg = w[1];
	if(!strcmp(cmd,"switch") && !strcmp(arg,"to"))
		return restorewords(n-2,w+2,options);
	/* New names and text never draw suggestions from existing files. */
	if(!strcmp(cmd,"create") && !strcmp(arg,"file")){
		if(n==3) *options = "with";
		if(n==4 && !strcmp(w[3],"with")) *options = "text";
	}else if(!strcmp(cmd,"rename")){
		if(n==2 && !moved) return !strcmp(arg,"folder") ? TabDir : TabFile;
		if(n==3) *options = "to";
	}else if(!strcmp(cmd,"copy") && !strcmp(arg,"file")){
		/* 'copy file to NAME' still copies a source named file. */
		if(n==2 || (n==3 && strcmp(w[2],"to"))) *options = "to";
		if(n==2 || (n==3 && !strcmp(w[2],"to")) || (n==4 && !strcmp(w[3],"to")))
			return moved ? TabNone : TabFile;
	}else if(!strcmp(cmd,"show")){
		if(n==2 && !strcmp(arg,"details")) *options = "for";
		if(n==3 && !strcmp(arg,"details") && !strcmp(w[2],"for") && !moved) return TabFile;
		if(n==2 && !strcmp(arg,"workspace"))
			return TabName;
		if(n==2 && !strcmp(arg,"all")) *options = "files";
		if(n==2 && !strcmp(arg,"available")) *options = "tools";
		if(n==2 && !strcmp(arg,"my")) *options = "current";
		if(n==3 && !strcmp(arg,"my") && !strcmp(w[2],"current")) *options = "workspace";
	}else if(!strcmp(cmd,"set") && !strcmp(arg,"build")){
		if(n==2) *options = "target";
		if(n==3 && !strcmp(w[2],"target")) *options = "to";
		if(n==4 && !strcmp(w[2],"target") && !strcmp(w[3],"to")) *options = profiles;
	}else if(!strcmp(cmd,"save") && !strcmp(arg,"workspace"))
		return TabNone;
	else if(n==2 && !strcmp(cmd,"use")) *options = "commands";
	else if(n==2 && !strcmp(cmd,"where") && !strcmp(arg,"am")) *options = "I";
	else if(n==2 && !strcmp(cmd,"go") && !strcmp(arg,"to")) return moved ? TabNone : TabDir;
	else if(n==2 && !strcmp(cmd,"copy")) *options = "to";
	else return moved ? TabNone : TabFile;
	return TabNone;
}
