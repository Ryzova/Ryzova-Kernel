# Compile a bounded command line into rc. Only fixed operation names and
# operators are emitted as syntax. Every data argument uses rc literal quoting.
function quote(s) {
    gsub(q, q q, s)
    return q s q
}
function fail() { bad=1; exit 1 }
function addword() {
    if (started) {
        kind[++n]="word"; word[n]=value
        value=""; started=0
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
    value=value t; started=1
}
function scan(   c,k) {
    for (i=1; i<=length(line); i++) {
        c=substr(line,i,1)
        if (!delim && c ~ /[ \t]/) { addword(); continue }
        if ((!win && c==q) || c=="\"") {
            if (delim==c) delim=""
            else if (!delim) delim=c
            else value=value c
            started=1; continue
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
# Standalone workspace phrases share the rc dispatcher's validation.
# Only the keywords and profiles ignore case. Names remain literal data.
function workspace(   verb,noun,cmd,j) {
    verb=tolower(word[1]); noun=tolower(word[2])
    if (verb=="help" && noun=="workspaces" && n==2) return "ryz help work"
    if (verb=="list" && noun=="workspaces") cmd="ryz work list"
    else if (verb=="save" && noun=="workspace") cmd="ryz work save"
    else if (verb=="show" && noun=="workspace") cmd="ryz work show"
    else if (verb=="switch" && noun=="to") cmd="ryz work use"
    else return ""
    for (j=3;j<=n;j++) {
        if (kind[j]!="word") fail()
        cmd=cmd " " quote(j==3 ? word[j] : tolower(word[j]))
    }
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
# English phrases occupy a whole line. Keep legacy dialect commands, including
# Windows copy SRC DST and set NAME=value, on their usual parsing path.
function phrase(    j,v,w,x,y) {
    v=tolower(word[1]); w=tolower(word[2]); x=tolower(word[3]); y=tolower(word[4])
    # Reserve the separator even with a missing destination. A Windows
    # two-argument copy can spell a literal destination named to as ./to.
    if (v=="copy" && n>=3 && x=="to") {
        if (n!=4 || kind[2]!="word" || kind[4]!="word") fail()
        return "ryz-copy-new " path(word[2]) " " path(word[4])
    }
    for (j=1;j<=n;j++) if (kind[j]!="word") return ""
    if (n==2 && v=="help" && w=="commands") return "ryz help cmd"
    if (n==3) {
        if (v=="create" && w=="folder") return "/bin/mkdir " path(word[3])
        if (v=="go" && w=="to") return "cd " path(word[3]) " || status=directory"
        if (v=="show" && w=="all" && x=="files") return "/bin/walk -n 1"
        if (v=="find" && w=="file") {
            if (!length(word[3]) || word[3] ~ /\// || (win && word[3] ~ /[\\:]/)) fail()
            return "ryz-find-file " quote(word[3])
        }
        if (v=="use" && x=="commands") return "ryz workflow " quote(w)
        if (v=="show" && w=="available" && x=="tools") return "ryz-tools"
        if (v=="explain" && w=="last" && x=="error") return "ryz-explain"
    }
    if (n==4 && v=="show" && w=="my" && x=="current" && y=="workspace")
        return "ryz-work-here"
    if (n==5 && v=="set" && w=="build" && x=="target" && y=="to")
        return "ryz target " quote(tolower(word[5]))
    return suggestion(v,w)
}
function command(   v,first,count,cmd,j,endopts,name,k,a) {
    if (kind[pos]!="word") fail()
    v=word[pos++]; if (win) v=tolower(v)
    first=pos
    while (kind[pos]=="word") pos++
    count=pos-first
    if (v=="ryz") {
        if (!count) fail()
        cmd="ryz"
        for (j=first;j<pos;j++) cmd=cmd " " quote(word[j])
        return cmd
    }
    if (!win && dialect!="linux" && dialect!="macos") fail()
    if (v==(win?"set":"export")) {
        if (count!=1) fail()
        a=word[first]; k=index(a,"="); name=substr(a,1,k-1)
        if (!k || name !~ /^[A-Za-z_][A-Za-z0-9_]*$/) fail()
        return "ryzt_" name "=" quote(substr(a,k+1))
    }
    if (v=="echo") {
        cmd="/bin/echo"
        for(j=first;j<pos;j++) cmd=cmd " " quote(word[j])
        return cmd
    }
    if (!win && count && word[first]=="--") { first++; count--; endopts=1 }
    if (v==(win?"type":"cat")) {
        if (count!=1 && (win || count || !hasinput)) fail()
        cmd="/bin/cat"
    } else if (v==(win?"dir":"ls")) {
        if (count>1) fail()
        cmd="/bin/ls"
    } else if (v=="cd" || v=="mkdir") {
        if (count!=1) fail()
        cmd=(v=="cd"?"cd":"/bin/mkdir")
    } else if (v==(win?"copy":"cp")) {
        if (count!=2) fail()
        cmd="/bin/cp"
    } else if (!win && v=="pwd" && !count) return "/bin/pwd"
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
    # A question mark is allowed only in this complete, fixed question.
    if (tolower($0) ~ /^[ \t]*where[ \t]+am[ \t]+i[?]?[ \t]*$/) {
        result="ryz-work-here"
        next
    }
    line=$0; scan(); if (!n) fail()
    result=workspace()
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
            result=result " " op path(word[pos++])
        }
        if (pos<=n) {
            if (++pos>n) fail()
            result=result " | "
        }
    }
}
END { if (!bad && NR==1) print result }
