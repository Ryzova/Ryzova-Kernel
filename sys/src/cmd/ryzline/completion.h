/* SPDX-License-Identifier: GPL-3.0-only */
/* Choose a single data source for the word at the cursor. No command execution. */
enum {
	TabNone, TabCommand, TabExplain, TabRyz, TabHelp, TabWork, TabWorkPreview,
	TabName, TabFile, TabDir,
	TabHints = 6, TabNameLen = 48
};

static char *workverbs[] = {"list", "probe", "run", "save", "show", "use", nil};
static char *profiles = "linux macintosh macos native windows";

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
		return "change copy create explain find list read save see switch";
	v = w[3];
	if(n==4){
		if(!strcmp(v,"change")) return "folders the";
		if(!strcmp(v,"list")) return "files workspaces";
		if(!strcmp(v,"switch")) return "workspaces";
		if(!strcmp(v,"see")) return "available";
		if(!strcmp(v,"copy") || !strcmp(v,"create") || !strcmp(v,"read")
		|| !strcmp(v,"find") || !strcmp(v,"save") || !strcmp(v,"explain"))
			return "a";
	}else if(n==5){
		if(!strcmp(v,"change") && !strcmp(w[4],"the")) return "build workflow";
		if(!strcmp(v,"see") && !strcmp(w[4],"available")) return "tools";
		if(!strcmp(w[4],"a")){
			if(!strcmp(v,"copy") || !strcmp(v,"read") || !strcmp(v,"find")) return "file";
			if(!strcmp(v,"create")) return "folder";
			if(!strcmp(v,"save")) return "workspace";
			if(!strcmp(v,"explain")) return "command";
		}
	}else if(n==6 && !strcmp(v,"change") && !strcmp(w[4],"the") && !strcmp(w[5],"build"))
		return "target";
	return nil;
}

/* Previous tokens are compared as words. Names and paths are matched
 * separately against the original runes, preserving their case. */
static int
tabcontext(Editline *l, int start, char **options, int *english)
{
	static char *next[][2] = {
		{"create", "folder"}, {"go", "to"}, {"find", "file"},
		{"read", "file"}, {"help", "commands questions workspaces"}, {"list", "workspaces"},
		{"save", "workspace"}, {"show", "all available my workspace"},
		{"switch", "to"}, {"set", "build"}, {"where", "am"},
	};
	char text[nelem(l->rune)+1], *words[9], **w, *cmd, *arg;
	int i, n, c, preview;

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
		return TabFile;
	}
	arg = w[1];
	if(!strcmp(cmd,"switch") && !strcmp(arg,"to"))
		return restorewords(n-2,w+2,options);
	if(!strcmp(cmd,"show")){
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
	else if(n==2 && !strcmp(cmd,"go") && !strcmp(arg,"to")) return TabDir;
	else if(n==2 && !strcmp(cmd,"copy")) *options = "to";
	else return TabFile;
	return TabNone;
}
