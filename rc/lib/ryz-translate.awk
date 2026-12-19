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
