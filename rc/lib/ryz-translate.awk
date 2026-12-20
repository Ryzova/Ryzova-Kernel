# Compile a bounded command line into rc. Only fixed operation names and
# operators are emitted as syntax. Every data argument uses rc literal quoting.
function quote(s) {
    gsub(q, q q, s)
    return q s q
}
function fail() { bad=1; exit 1 }
function addword() {
    if (started) {
        kind[++n]="word"; word[n]=value; plain[n]=!literal
        value=""; started=literal=0
    }
}
function variable(   name,t,k) {
    t=substr(line,i+1)
    if (win) {
        k=index(t,"%")
        if (!k) fail()
        name=substr(t,1,k-1); i+=k
    } else {
        if (!match(t,/^[A-Za-z_][A-Za-z0-9_]*/)) fail()
        name=substr(t,1,RLENGTH); i+=length(name)
    }
    if (name !~ /^[A-Za-z_][A-Za-z0-9_]*$/) fail()
    t=ENVIRON["ryzt_" name]
    if (t ~ /[\r\n]/) fail()
    value=value t; started=literal=1
}
function scan(   c,k) {
    for (i=1; i<=length(line); i++) {
        c=substr(line,i,1)
        if (!delim && c ~ /[ \t]/) { addword(); continue }
        if ((!win && c==q) || c=="\"") {
            if (delim==c) delim=""
            else if (!delim) delim=c
            else value=value c
            started=literal=1; continue
        }
        if (delim!=q && ((win && c=="%") || (!win && c=="$"))) { variable(); continue }
        if (!delim && (c=="|" || c==">" || c=="<")) {
            addword()
            if (c==">" && substr(line,i+1,1)==">") { c=">>"; i++ }
            kind[++n]=c; continue
        }
        if (!delim && index(";&^(){}*?",c)) fail()
        if (!win && delim!=q && (c==sprintf("%c",96) || c=="\\")) fail()
        value=value c; started=1
    }
    if (delim) fail()
    addword()
}
function path(s) {
    if (win) gsub(/\\/, "/", s)
    if (!length(s) || s ~ /^\// || s ~ /[\r\n]/ || (win && s ~ /[:*?]/)) fail()
    return quote("./" s)
}
# Only fixed questions can select an example. The example is printed as data.
function question(s,    example) {
    gsub(/[ \t]+/, " ", s)
    sub(/^ ?how (do|can) i /, "", s)
    sub(/ ?[?]? ?$/, "", s)
    if (s=="read a file") {
        if (win) example="type notes.txt"
        else if (dialect=="linux" || dialect=="macos") example="cat notes.txt"
        else example="read file notes.txt"
    } else if (s=="copy a file") example="copy notes.txt to backup.txt"
    else if (s=="create a file") example="create file notes.txt with text \"Hello\""
    else if (s=="rename a file") example="rename file notes.txt to draft.txt"
    else if (s=="rename a folder") example="rename folder Drafts to Reports"
    else if (s=="see file details") example="show details for notes.txt"
    else if (s=="chain commands") example="create folder Project and go to Project"
    else if (s=="create a folder" || s=="make a folder") example="create folder \"Project A\""
    else if (s=="change folders" || s=="change directory") example="go to \"Project A\""
    else if (s=="list files" || s=="show files") example="show all files"
    else if (s=="find a file") example="find file notes.txt"
    else if (s=="count files") example="count files"
    else if (s=="count folders") example="count folders"
    else if (s=="find folders") example="find folders named Reports"
    else if (s=="find files by name") example="find files ending with .txt"
    else if (s=="find large files") example="find files larger than 1 MB"
    else if (s=="find the largest files") example="show 5 largest files"
    else if (s=="save a workspace") example="save workspace David"
    else if (s=="list workspaces") example="list workspaces"
    else if (s=="switch workspaces" || s=="switch to a workspace") example="switch to David"
    else if (s=="change the workflow") example="use windows commands"
    else if (s=="change the build target") example="set build target to linux"
    else if (s=="see available tools") example="show available tools"
    else if (s=="explain a command") example="explain copy notes.txt to backup.txt"
    else if (s ~ /^[a-z ]+$/) return "ryz-suggest " quote("help questions")
    else fail()
    return "/bin/echo " quote("Try " example)
}
# The parser annotates each operation with fixed text. END discards the
# compiled command in preview mode, even if a later stage has no annotation.
function effect(message,code) {
    if (preview) {
        if (nextnote) {
            message="If successful, " tolower(substr(message,1,1)) substr(message,2)
            nextnote=0
        }
        notes=notes " " message
        if (length(notes)>(chaining ? 2048 : 1024)) fail()
    }
    return code
}
function profile(s) { return s ~ /^(native|linux|windows|macos|macintosh)$/ }
# Validate previews and every step of a chain without opening any records.
function worknote(action,first,last,fold,    name,option,p) {
    if (action=="list" && first>last) return effect("List saved workspaces.")
    name=word[first]
    if (first>last || length(name)>48 || name !~ /^[a-zA-Z0-9_][a-zA-Z0-9_-]*$/) fail()
    if (action=="save" && first==last)
        return effect("Save the directory, workflow and target as a new workspace.")
    if (action=="show" && first==last)
        return effect("Show the saved workspace settings without switching.")
    if (action!="use") fail()
    effect("Switch to the saved workspace directory, workflow and target.")
    for (p=first+1;p<=last;p+=2) {
        option=fold ? tolower(word[p]) : word[p]
        if (p==last || !profile(fold ? tolower(word[p+1]) : word[p+1])) fail()
        if (p==first+1 && option=="using") effect("Override the workflow for this switch.")
        else if (p+1==last && option=="for") effect("Override the target for this switch.")
        else fail()
    }
}
function ryznote(first,count,    op,action) {
    op=word[first]
    if (op=="work") {
        if (count==1) return effect("List saved workspaces and show a usage hint.")
        action=word[first+1]
        if (action ~ /^(list|save|show|use)$/) return worknote(action,first+2,first+count-1,0)
        if (action!="probe" && action!="run" && count==2)
            return worknote("use",first+1,first+1,0)
    }
    if (op=="workflow" || op=="target") {
        if (count==1) return effect(op=="workflow" ? "Show the workflow." : "Show the build target.")
        if (count==2 && profile(word[first+1]))
            return effect(op=="workflow" ? "Change only the command workflow." : "Change only the build target.")
    }
    fail()
}
# Standalone workspace phrases share the rc dispatcher's validation.
# Only the keywords and profiles ignore case. Names remain literal data.
function workspace(   verb,noun,cmd,j,action) {
    verb=tolower(word[1]); noun=tolower(word[2])
    if (verb=="help" && noun=="workspaces" && n==2) return effect("Show workspace help.","ryz help work")
    if (verb=="list" && noun=="workspaces") action="list"
    else if (verb=="save" && noun=="workspace") action="save"
    else if (verb=="show" && noun=="workspace") action="show"
    else if (verb=="switch" && noun=="to") action="use"
    else return ""
    cmd="ryz work " action
    for (j=3;j<=n;j++) {
        if (kind[j]!="word") fail()
        cmd=cmd " " quote(j==3 ? word[j] : tolower(word[j]))
    }
    if (preview || chaining) worknote(action,3,n,1)
    return cmd
}
# Compare only a candidate verb with a fixed keyword. Stop after one edit.
function nearverb(s,t,    i,a,b) {
    if (length(s)<3 || length(s)>length(t)+1 || length(t)>length(s)+1 || s==t) return 0
    for (i=1;i<=length(s) && substr(s,i,1)==substr(t,i,1);i++) {}
    a=substr(s,i); b=substr(t,i)
    if (length(a)>length(b)) return substr(a,2)==b
    if (length(b)>length(a)) return substr(b,2)==a
    return substr(a,2)==substr(b,2) || (substr(a,1,1)==substr(b,2,1) &&
           substr(a,2,1)==substr(b,1,1) && substr(a,3)==substr(b,3))
}
# A suggestion is a diagnostic only. Never compile the corrected operation.
function suggestion(v,w,    example) {
    if (n!=3 || v !~ /^[a-z]+$/) return ""
    if (w=="to" && nearverb(v,"switch")) {
        example="switch to NAME"
        if (length(word[3])<=48 && word[3] ~ /^[A-Za-z0-9_][A-Za-z0-9_-]*$/)
            example="switch to " word[3]
    } else if (w=="folder" && nearverb(v,"create")) example="create folder PATH"
    else if (w=="file" && nearverb(v,"find")) example="find file NAME"
    else if (w=="workspace" && nearverb(v,"save")) example="save workspace NAME"
    else if (w=="workspace" && nearverb(v,"show")) example="show workspace NAME"
    else return ""
    return "ryz-suggest " quote(example)
}
# Keep scaled sizes within the exact integer range of awk numbers.
function searchbytes(amount,unit,    digits,scale) {
    if (!match(amount,/^[0-9]+/)) fail()
    digits=substr(amount,1,RLENGTH)
    if (RLENGTH<length(amount)) {
        if (length(unit)) fail()
        unit=substr(amount,RLENGTH+1)
    }
    unit=tolower(unit)
    if (unit=="" || unit=="b" || unit=="byte" || unit=="bytes") {
        if (length(digits)>15) fail()
        return digits
    }
    if (length(digits)>6) fail()
    if (unit=="kb") scale=1000
    else if (unit=="mb") scale=1000000
    else if (unit=="gb") scale=1000000000
    else if (unit=="kib") scale=1024
    else if (unit=="mib") scale=1048576
    else if (unit=="gib") scale=1073741824
    else fail()
    return sprintf("%.0f", digits*scale)
}
# Parse one optional name filter and one optional size filter, in that order.
# Only a fixed helper receives the query. No path or term becomes rc syntax.
function searchphrase(action,    p,type,mode,term,cmp,bytes,cmd,msg) {
    p=2
    if (action=="show") {
        action="5"
        if (word[p] ~ /^[0-9]+$/) {
            action=word[p++]
            if (action !~ /^([1-9]|1[0-9]|20)$/) fail()
        }
        if (tolower(word[p++])!="largest" || tolower(word[p])!="files") fail()
        msg="Show the largest matching files by byte size."
    }
    type=tolower(word[p++])
    if (type!="files" && type!="folders") fail()
    if (action=="count") msg=type=="files" ? "Count matching files." : "Count matching folders."
    if (action=="find") msg=type=="files" ? "List matching files." : "List matching folders."
    mode="all"; term="-"; cmp="any"; bytes="0"
    if (p<=n && tolower(word[p]) ~ /^(named|starting|ending)$/) {
        mode=tolower(word[p++])
        if (mode!="named" && tolower(word[p++])!="with") fail()
        term=word[p++]
        if (!length(term) || term ~ /\// || (win && term ~ /[\\:]/)) fail()
        msg=msg " Match names literally, including case."
        if (p<=n) {
            if (p==n || tolower(word[p])!="and") fail()
            p++
        }
    }
    if (p<=n) {
        if (type!="files" || (n-p!=2 && n-p!=3)) fail()
        cmp=tolower(word[p])
        if ((cmp!="larger" && cmp!="smaller") || tolower(word[p+1])!="than") fail()
        if (n-p==3 && !length(word[n])) fail()
        bytes=searchbytes(word[p+2],n-p==3 ? word[n] : "")
        if (cmp=="larger") msg=msg " Keep only files above the size limit."
        else msg=msg " Keep only files below the size limit."
    }
    cmd="ryz-search " quote(action) " " quote(type) " " quote(mode) " " quote(term)
    return effect(msg " Search up to 16 levels.",cmd " " quote(cmp) " " quote(bytes))
}
# File management uses a relative path and a single new basename. Validate
# even in a preview or a later step, before an earlier step can run.
function filepath(s,folder) {
    if (win) gsub(/\\/, "/", s)
    if (folder) sub(/\/$/, "", s)
    sub(/^\.\//, "", s)
    if (s ~ /[\001-\037\177]/ || s ~ /(^|\/)\.\.?($|\/)/ || index(s,"//") ||
        s ~ /\/$/ || length(s)+2>=1024) fail()
    return s
}
function filephrase(v,w,    src,dest,cmd,parent) {
    if (v=="create" && w=="file") {
        if (n!=3 && !(n==6 && tolower(word[4])=="with" && tolower(word[5])=="text")) fail()
        cmd="ryz-file new " path(filepath(word[3],0))
        if (n==3) return effect("Create a new empty file.",cmd)
        if (length(word[6])>8192) fail()
        return effect("Create a new file with one line of text.",cmd " " quote(word[6]))
    }
    if (v=="rename") {
        if (n!=5 || (w!="file" && w!="folder") || tolower(word[4])!="to") fail()
        src=filepath(word[3],w=="folder")
        dest=word[5]
        parent=src
        sub(/[^\/]*$/, "", parent)
        if (!length(dest) || dest=="." || dest==".." || dest ~ /[\001-\037\177\/]/ ||
            length(parent)+length(dest)+2>=1024 || (win && dest ~ /[\\:*?]/)) fail()
        return effect("Rename the " w " in the same folder without replacing another name.",
                      "ryz-file rename " w " " path(src) " " quote(dest))
    }
    if (n==4 && v=="show" && w=="details" && tolower(word[3])=="for")
        return effect("Show the type and file size without reading contents.",
                      "ryz-file details " path(filepath(word[4],1)))
    return ""
}
# English phrases occupy a whole step. Keep legacy dialect commands, including
# Windows copy SRC DST and set NAME=value, on their usual parsing path.
function phrase(    j,v,w,x,y) {
    v=tolower(word[1]); w=tolower(word[2]); x=tolower(word[3]); y=tolower(word[4])
    # Reserve the separator even with a missing destination. A Windows
    # two-argument copy can spell a literal destination named to as ./to.
    if (v=="copy" && n==5 && w=="file" && y=="to") {
        for (j=1;j<=n;j++) if (kind[j]!="word") fail()
        return effect("Copy to a new file without replacing an existing file.",
                      "ryz-copy-new " path(word[3]) " " path(word[5]))
    }
    if (v=="copy" && n>=3 && x=="to") {
        if (n!=4 || kind[2]!="word" || kind[4]!="word") fail()
        return effect("Copy to a new file without replacing an existing file.",
                      "ryz-copy-new " path(word[2]) " " path(word[4]))
    }
    for (j=1;j<=n;j++) if (kind[j]!="word") return ""
    if (v=="rename" || (v=="create" && w=="file") || (v=="show" && w=="details"))
        return filephrase(v,w)
    if (v=="count" || (v=="find" && (w=="files" || w=="folders")) ||
        (v=="show" && (w=="largest" || w ~ /^[0-9]+$/))) return searchphrase(v)
    if (n==2 && v=="help" && w=="search") return effect("Show file search help.","ryz-search-help")
    if (n==2 && v=="help" && w=="files") return effect("Show file management help.","ryz-file-help")
    if (n==2 && v=="help" && w=="chains") return effect("Show command chain help.","ryz-chains")
    if (n==2 && v=="help" && w=="commands") return effect("Show command help.","ryz help cmd")
    if (n==2 && v=="help" && w=="questions") return effect("Show example questions.","ryz-questions")
    if (n==3) {
        if (chaining && v=="where" && w=="am" && x=="i")
            return effect("Show the current directory, workflow and build target.","ryz-work-here")
        if (v=="create" && w=="folder") return effect("Create a directory.","/bin/mkdir " path(word[3]))
        if (v=="read" && w=="file") return effect("Read a file to standard output.","/bin/cat " path(word[3]))
        if (v=="go" && w=="to") return effect("Change the current directory.","cd " path(word[3]) " || status=directory")
        if (v=="show" && w=="all" && x=="files") return effect("List the current directory, including hidden names.","/bin/walk -n 1")
        if (v=="find" && w=="file") {
            if (!length(word[3]) || word[3] ~ /\// || (win && word[3] ~ /[\\:]/)) fail()
            return effect("Find an exact file name up to 16 levels deep.","ryz-find-file " quote(word[3]))
        }
        if (v=="use" && x=="commands") {
            if ((preview || chaining) && !profile(w)) fail()
            return effect("Change only the command workflow.","ryz workflow " quote(w))
        }
        if (v=="show" && w=="available" && x=="tools") return effect("Check which terminal tools are installed.","ryz-tools")
        if (!preview && v=="explain" && w=="last" && x=="error") return "ryz-explain"
    }
    if (n==4 && v=="show" && w=="my" && x=="current" && y=="workspace")
        return effect("Show the current directory, workflow and build target.","ryz-work-here")
    if (n==5 && v=="set" && w=="build" && x=="target" && y=="to") {
        if ((preview || chaining) && !profile(tolower(word[5]))) fail()
        return effect("Change only the build target.","ryz target " quote(tolower(word[5])))
    }
    return (preview || chaining) ? "" : suggestion(v,w)
}
# Only a bare "and VERB" separates steps. A name such as "and" and the
# conjunction in "ending with .txt and larger than 1 KB" remain operands.
function chainverb(p) {
    return plain[p] && tolower(word[p]) ~ /^(create|go|copy|read|rename|show|find|count|save|switch|use|set|list|help|where)$/
}
function chain(    p,steps,k,first,folder,cmd,out) {
    if (!chainverb(1)) return ""
    for (p=1;p<=n;p++) {
        if (kind[p]!="word") return ""
        if (p>=3 && p<n && plain[p] && tolower(word[p])=="and" && chainverb(p+1)) {
            if (++steps>=8) fail()
            cut[steps]=p
        }
    }
    if (!steps) return ""
    chaining=1
    cut[++steps]=n+1
    for (p=1;p<=n;p++) original[p]=word[p]
    first=1
    for (k=1;k<=steps;k++) {
        # Reuse the single-phrase parsers, keeping all syntax checks ahead
        # of evaluation. Never fall back to a dialect command in a chain.
        for (p=1;p<=n;p++) delete word[p]
        n=0
        for (p=first;p<cut[k];p++) word[++n]=original[p]
        first=cut[k]+1
        if (n==2 && tolower(word[1])=="go" && tolower(word[2])=="there") {
            if (!length(folder)) fail()
            word[2]="to"; word[++n]=folder
        }
        nextnote=k>1
        cmd=workspace()
        if (!length(cmd)) cmd=phrase()
        if (!length(cmd)) fail()
        folder=(tolower(word[1])=="create" && tolower(word[2])=="folder" ? word[3] : "")
        # Braces group a step's own error handler in the current rc shell.
        out=out (k>1 ? " && " : "") "{ " cmd " }"
    }
    return out
}
function command(   v,first,count,cmd,j,endopts,name,k,a) {
    if (kind[pos]!="word") fail()
    v=word[pos++]; if (win) v=tolower(v)
    first=pos
    while (kind[pos]=="word") pos++
    count=pos-first
    if (v=="ryz") {
        if (!count) fail()
        if (preview) ryznote(first,count)
        cmd="ryz"
        for (j=first;j<pos;j++) cmd=cmd " " quote(word[j])
        return cmd
    }
    if (!win && dialect!="linux" && dialect!="macos") fail()
    if (v==(win?"set":"export")) {
        if (count!=1) fail()
        a=word[first]; k=index(a,"="); name=substr(a,1,k-1)
        if (!k || name !~ /^[A-Za-z_][A-Za-z0-9_]*$/) fail()
        return effect("Set a translated shell variable.","ryzt_" name "=" quote(substr(a,k+1)))
    }
    if (v=="echo") {
        cmd=effect("Print text.","/bin/echo")
        for(j=first;j<pos;j++) cmd=cmd " " quote(word[j])
        return cmd
    }
    if (!win && count && word[first]=="--") { first++; count--; endopts=1 }
    if (v==(win?"type":"cat")) {
        if (count!=1 && (win || count || !hasinput)) fail()
        cmd=effect(count ? "Read a file." : "Read standard input.","/bin/cat")
    } else if (v==(win?"dir":"ls")) {
        if (count>1) fail()
        cmd=effect("List a path.","/bin/ls")
    } else if (v=="cd" || v=="mkdir") {
        if (count!=1) fail()
        cmd=(v=="cd" ? effect("Change the current directory.","cd") : effect("Create a directory.","/bin/mkdir"))
    } else if (v==(win?"copy":"cp")) {
        if (count!=2) fail()
        cmd=effect("Copy a file. This may overwrite an existing file.","/bin/cp")
    } else if (!win && v=="pwd" && !count) return effect("Show the current directory.","/bin/pwd")
    else fail()
    for(j=first;j<pos;j++) {
        if (!win && !endopts && word[j] ~ /^-/) fail()
        cmd=cmd " " path(word[j])
    }
    return cmd
}
BEGIN { q=sprintf("%c",39); win=(dialect=="windows") }
{
    if (NR!=1 || length($0)>8192 || $0 ~ /[\r]/) fail()
    lower=tolower($0)
    if (lower ~ /^[ \t]*how[ \t]+(do|can)[ \t]+i[ \t]+/) {
        result=question(lower)
        next
    }
    line=$0
    if (lower ~ /^[ \t]*(explain[ \t]+)?where[ \t]+am[ \t]+i[?]?[ \t]*$/) {
        preview=(lower ~ /^[ \t]*explain/)
        result=effect("Show the current directory, workflow and build target.","ryz-work-here")
        next
    }
    scan(); if (!n) fail()
    if (tolower(word[1])=="explain" && !(n==3 && tolower(word[2])=="last" && tolower(word[3])=="error")) {
        preview=1
        for (j=1;j<n;j++) {
            word[j]=word[j+1]
            kind[j]=kind[j+1]
            plain[j]=plain[j+1]
        }
        delete word[n]; delete kind[n]; delete plain[n]; n--
        if (!n) fail()
    }
    result=chain()
    if (!length(result)) result=workspace()
    if (!length(result)) result=phrase()
    if (length(result)) next
    pos=1
    while (pos<=n) {
        hasinput=(pos>1)
        for (j=pos;j<=n && kind[j]!="|";j++) if (kind[j]=="<") hasinput=1
        result=result command()
        input=output=0
        while (pos<=n && kind[pos]!="|") {
            op=kind[pos++]
            if (op!="<" && op!=">" && op!=">>") fail()
            if ((op=="<" && ++input>1) || (op!="<" && ++output>1)) fail()
            if (kind[pos]!="word") fail()
            if (op=="<") effect("Take input from a file.")
            else if (op==">") effect("Write output to a file and replace any previous contents.")
            else effect("Append output to a file.")
            result=result " " op path(word[pos++])
        }
        if (pos<=n) {
            if (++pos>n) fail()
            effect("Pipe output to the next command.")
            result=result " | "
        }
    }
}
END {
    if (!bad && NR==1) {
        if (!preview) print result
        else if (length(notes)) print "/bin/echo " quote("Preview only." notes)
        else exit 1
    }
}
