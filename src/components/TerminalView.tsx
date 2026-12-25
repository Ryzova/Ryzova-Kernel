import { useEffect, useRef, useState } from 'react';
import { Play, RotateCcw, Terminal as TerminalIcon } from 'lucide-react';
import type { Q9EvidenceFile, ValidationRecordSummary } from '../types';

type Workflow = 'native' | 'windows' | 'linux' | 'macos';
type Target = 'native' | 'windows' | 'linux' | 'macos';

interface TermLine {
  id: number;
  kind: 'cmd' | 'out' | 'err' | 'sys';
  text: string;
  prompt?: string;
}

interface FsNode {
  type: 'dir' | 'file';
  content?: string;
}

const INITIAL_FS: Record<string, FsNode> = {
  '/': { type: 'dir' },
  '/tmp': { type: 'dir' },
  '/tmp/demo': { type: 'dir' },
  '/dev': { type: 'dir' },
  '/dev/ryzova': { type: 'dir' },
  '/dev/ryzova/version': { type: 'file', content: 'Ryzova Kernel 0.1.0-dev\n' },
  '/rc': { type: 'dir' },
  '/rc/lib': { type: 'dir' },
  '/rc/lib/ryz-env': {
    type: 'file',
    content: '# Browser simulation of /rc/lib/ryz-env (T4 bounded command layer)\n',
  },
  '/tmp/demo/README.txt': {
    type: 'file',
    content: 'Scratch namespace for simulated T4 / T8 commands.\nTry: ryz start -> ryz env windows -> ryz shell\n',
  },
};

const T8_SEQUENCE = [
  'ryz start',
  'ryz env windows',
  'ryz shell',
  'set NAME=Ryzova',
  'echo %NAME% >hello.txt',
  'type hello.txt',
  'ryz env trans macintosh windows',
  'cat hello.txt',
  'ryz status',
  'exit',
  'ryz stop',
  'pwd',
];

function normalizeWorkflow(raw: string): Workflow | null {
  const v = raw.toLowerCase();
  if (v === 'win' || v === 'windows') return 'windows';
  if (v === 'lin' || v === 'linux') return 'linux';
  if (v === 'mac' || v === 'macos' || v === 'macintosh' || v === 'darwin') return 'macos';
  if (v === 'native' || v === 'rc' || v === 'plan9') return 'native';
  return null;
}

function resolveVfsPath(cwd: string, input: string): string {
  const cleaned = input.replace(/\\/g, '/').trim();
  if (!cleaned) return cwd;
  const base = cleaned.startsWith('/') ? cleaned : `${cwd}/${cleaned}`;
  const parts = base.split('/');
  const out: string[] = [];
  for (const part of parts) {
    if (!part || part === '.') continue;
    if (part === '..') out.pop();
    else out.push(part);
  }
  return '/' + out.join('/');
}

function dirname(p: string): string {
  const idx = p.lastIndexOf('/');
  if (idx <= 0) return '/';
  return p.slice(0, idx);
}

function tokenize(line: string): string[] {
  const tokens: string[] = [];
  let cur = '';
  let quote: '"' | "'" | null = null;
  for (let i = 0; i < line.length; i++) {
    const ch = line[i];
    if (quote) {
      if (ch === quote) quote = null;
      else cur += ch;
    } else if (ch === '"' || ch === "'") {
      quote = ch;
    } else if (ch === ' ' || ch === '\t') {
      if (cur) {
        tokens.push(cur);
        cur = '';
      }
    } else if (ch === '>' || ch === '<' || ch === '|') {
      if (cur) {
        tokens.push(cur);
        cur = '';
      }
      if (ch === '>' && line[i + 1] === '>') {
        tokens.push('>>');
        i++;
      } else {
        tokens.push(ch);
      }
    } else {
      cur += ch;
    }
  }
  if (cur) tokens.push(cur);
  return tokens;
}

interface Props {
  onOpenFile: (repoPath: string) => void;
}

export default function TerminalView({ onOpenFile }: Props) {
  const lineId = useRef(1);
  const endRef = useRef<HTMLDivElement>(null);
  const inputRef = useRef<HTMLInputElement>(null);
  const demoTimerRef = useRef<number | null>(null);

  const [lines, setLines] = useState<TermLine[]>([
    {
      id: 0,
      kind: 'sys',
      text: 'Ryzova Kernel 0.1.0-dev — browser T4 command simulator (Node.js container, no QEMU / no mk toolchain)',
    },
    {
      id: -1,
      kind: 'sys',
      text: 'Type "help" for commands, "read README.md" to inspect real repo files, or click "Run T8 Demo".',
    },
  ]);

  const [input, setInput] = useState('');
  const [history, setHistory] = useState<string[]>([]);
  const [histIdx, setHistIdx] = useState<number>(-1);
  const [ryzStarted, setRyzStarted] = useState(false);
  const [inShell, setInShell] = useState(false);
  const [workflow, setWorkflow] = useState<Workflow>('native');
  const [target, setTarget] = useState<Target>('native');
  const [cwd, setCwd] = useState('/tmp/demo');
  const [savedCwd, setSavedCwd] = useState('/tmp/demo');
  const [envVars, setEnvVars] = useState<Record<string, string>>({});
  const [fs, setFs] = useState<Record<string, FsNode>>(INITIAL_FS);
  const [runningDemo, setRunningDemo] = useState(false);
  const [pendingPaste, setPendingPaste] = useState<string[] | null>(null);
  const [searchMode, setSearchMode] = useState(false);
  const [searchQuery, setSearchQuery] = useState('');

  const stateRef = useRef({ ryzStarted, inShell, workflow, target, cwd, savedCwd, envVars, fs });
  stateRef.current = { ryzStarted, inShell, workflow, target, cwd, savedCwd, envVars, fs };

  useEffect(() => {
    endRef.current?.scrollIntoView({ behavior: 'smooth' });
  }, [lines]);

  useEffect(() => {
    return () => {
      if (demoTimerRef.current) window.clearTimeout(demoTimerRef.current);
    };
  }, []);

  function append(kind: TermLine['kind'], text: string, prompt?: string) {
    setLines((prev) => [...prev, { id: lineId.current++, kind, text, prompt }]);
  }

  function currentPrompt(st = stateRef.current): string {
    if (!st.inShell) return 'term% ';
    if (st.workflow === 'windows') return `ryz[win->${st.target}] ${st.cwd}> `;
    if (st.workflow === 'macos') return `ryz[mac->${st.target}] ${st.cwd}% `;
    if (st.workflow === 'linux') return `ryz[linux->${st.target}] ${st.cwd}$ `;
    return `ryz[rc] ${st.cwd}% `;
  }

  function expandVars(raw: string, wf: Workflow, vars: Record<string, string>): string {
    if (wf === 'windows') {
      return raw.replace(/%([A-Za-z_][A-Za-z0-9_]*)%/g, (_, k) => vars[k] ?? '');
    }
    return raw.replace(/\$([A-Za-z_][A-Za-z0-9_]*)/g, (_, k) => vars[k] ?? '');
  }

  function resetSession() {
    if (demoTimerRef.current) {
      window.clearTimeout(demoTimerRef.current);
      demoTimerRef.current = null;
    }
    setRunningDemo(false);
    setRyzStarted(false);
    setInShell(false);
    setWorkflow('native');
    setTarget('native');
    setCwd('/tmp/demo');
    setSavedCwd('/tmp/demo');
    setEnvVars({});
    setFs(INITIAL_FS);
    setLines([
      {
        id: lineId.current++,
        kind: 'sys',
        text: 'Session reset. Scratch namespace restored to /tmp/demo.',
      },
    ]);
  }

  function execStage(
    tokens: string[],
    stdin: string,
    wf: Workflow,
    st: typeof stateRef.current,
    localFs: Record<string, FsNode>,
    localEnv: Record<string, string>,
    localCwd: string
  ): { out: string; err: string; newCwd: string; changedFs: boolean; changedEnv: boolean } {
    if (tokens.length === 0) return { out: '', err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
    const cmdRaw = tokens[0];
    const cmd = wf === 'windows' ? cmdRaw.toLowerCase() : cmdRaw;
    const args = tokens.slice(1).map((a) => expandVars(a, wf, localEnv));

    if (cmd === 'echo') {
      return { out: args.join(' ') + '\n', err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
    }

    if (cmd === 'pwd') {
      return { out: localCwd + '\n', err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
    }

    if (cmd === 'cd') {
      const dest = resolveVfsPath(localCwd, args[0] || '/tmp/demo');
      const node = localFs[dest];
      if (!node || node.type !== 'dir') {
        return { out: '', err: `cd: directory not found: ${dest}`, newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      return { out: '', err: '', newCwd: dest, changedFs: false, changedEnv: false };
    }

    if (cmd === 'mkdir') {
      if (!args[0]) return { out: '', err: 'mkdir: missing path', newCwd: localCwd, changedFs: false, changedEnv: false };
      const dest = resolveVfsPath(localCwd, args[0]);
      if (localFs[dest]) return { out: '', err: `mkdir: already exists: ${dest}`, newCwd: localCwd, changedFs: false, changedEnv: false };
      if (!localFs[dirname(dest)]) {
        return { out: '', err: `mkdir: parent missing: ${dirname(dest)}`, newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      localFs[dest] = { type: 'dir' };
      return { out: '', err: '', newCwd: localCwd, changedFs: true, changedEnv: false };
    }

    if ((wf === 'windows' && cmd === 'dir') || (wf !== 'windows' && cmd === 'ls')) {
      const dirPath = resolveVfsPath(localCwd, args[0] || localCwd);
      const node = localFs[dirPath];
      if (!node || node.type !== 'dir') {
        return { out: '', err: `${cmd}: not a directory: ${dirPath}`, newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      const prefix = dirPath === '/' ? '/' : dirPath + '/';
      const children = Object.keys(localFs)
        .filter((k) => k !== dirPath && k.startsWith(prefix))
        .map((k) => k.slice(prefix.length))
        .filter((rel) => !rel.includes('/'))
        .sort()
        .map((name) => {
          const child = localFs[prefix + name];
          return child.type === 'dir' ? `${name}/` : `${name}\t(${(child.content || '').length} B)`;
        });
      return {
        out: (children.length ? children.join('\n') : '(empty)') + '\n',
        err: '',
        newCwd: localCwd,
        changedFs: false,
        changedEnv: false,
      };
    }

    if ((wf === 'windows' && cmd === 'type') || (wf !== 'windows' && cmd === 'cat')) {
      if (args.length === 0) {
        return { out: stdin, err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      let combined = '';
      for (const a of args) {
        const p = resolveVfsPath(localCwd, a);
        const node = localFs[p];
        if (!node || node.type !== 'file') {
          return { out: combined, err: `${cmd}: file not found: ${p}`, newCwd: localCwd, changedFs: false, changedEnv: false };
        }
        combined += node.content || '';
      }
      return { out: combined, err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
    }

    if ((wf === 'windows' && cmd === 'copy') || (wf !== 'windows' && cmd === 'cp')) {
      if (args.length < 2) {
        return { out: '', err: `${cmd}: usage: ${cmd} <src> <dst>`, newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      const src = resolveVfsPath(localCwd, args[0]);
      const dst = resolveVfsPath(localCwd, args[1]);
      const srcNode = localFs[src];
      if (!srcNode || srcNode.type !== 'file') {
        return { out: '', err: `${cmd}: source not found: ${src}`, newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      localFs[dst] = { type: 'file', content: srcNode.content || '' };
      return { out: '', err: '', newCwd: localCwd, changedFs: true, changedEnv: false };
    }

    if ((wf === 'windows' && cmd === 'set') || (wf !== 'windows' && cmd === 'export')) {
      const assignment = tokens.slice(1).join(' ');
      const eq = assignment.indexOf('=');
      if (eq <= 0) {
        const list = Object.entries(localEnv)
          .map(([k, v]) => `${k}=${v}`)
          .join('\n');
        return { out: list ? list + '\n' : '(no variables set)\n', err: '', newCwd: localCwd, changedFs: false, changedEnv: false };
      }
      const key = assignment.slice(0, eq).trim();
      const val = expandVars(assignment.slice(eq + 1), wf, localEnv);
      localEnv[key] = val;
      return { out: '', err: '', newCwd: localCwd, changedFs: false, changedEnv: true };
    }

    return {
      out: '',
      err: `${cmd}: unsupported in bounded ${st.workflow} workflow (try "help")`,
      newCwd: localCwd,
      changedFs: false,
      changedEnv: false,
    };
  }

  async function executeLine(rawInput: string) {
    const line = rawInput.trim();
    const st = stateRef.current;
    const prompt = currentPrompt(st);
    append('cmd', line, prompt);
    if (!line) return;

    setHistory((prev) => [line, ...prev.slice(0, 49)]);
    setHistIdx(-1);

    if (line === 'clear') {
      setLines([]);
      return;
    }

    if (line === 'help') {
      append(
        'out',
        [
          'Ryzova T4 workflow commands (in-browser simulation):',
          '  ryz start | stop | status',
          '  ryz env <native|linux|windows|macos>',
          '  ryz env trans <workflow> <target>',
          '  ryz shell          enter translated command loop',
          '  exit               leave ryz shell back to rc',
          '  Windows workflow:  type, dir, copy, set NAME=val, %NAME%, cd, mkdir, echo',
          '  Linux/macOS:       cat, ls, cp, export NAME=val, $NAME, cd, mkdir, echo, pwd',
          '  Redirection/pipes: <, >, >>, |',
          '',
          'Live repository API commands:',
          '  q9                 show Q9 paired jq stats from docs/evidence/q9/',
          '  validations        list records from docs/validation/',
          '  files [query]      search accessible repo files',
          '  read <path>        open a repo file in the Repo Files viewer',
          '  cat /dev/ryzova/version',
          '',
          'Note: native kernel build (mk), QEMU boot, and /sys or /ryzova sources are not in this container.',
        ].join('\n')
      );
      return;
    }

    // Live API repo helpers
    if (line === 'q9') {
      try {
        const res = await fetch('/api/q9');
        const data = (await res.json()) as { files: Q9EvidenceFile[] };
        const paired = data.files.find((f) => f.filename === '49035769623-paired-and-pr.json');
        if (!paired) {
          append('err', 'q9: paired evidence file not found');
          return;
        }
        const rows = paired.profiles.map(
          (p) =>
            `  ${p.profile.padEnd(8)} n=${String(p.count).padEnd(3)} med=${p.medianMs}ms  p95=${p.p95Ms}ms/${p.budgetMs}ms  cpu_max=${p.maxCpuS}s  ${p.passedLatencyBudget ? 'PASS' : 'OVER'}`
        );
        append('out', `Run ${paired.runId} (${paired.runsCount} paired runs, ${paired.totalTrials} trials):\n${rows.join('\n')}`);
      } catch (e: any) {
        append('err', `q9: ${e?.message || 'request failed'}`);
      }
      return;
    }

    if (line === 'validations') {
      try {
        const res = await fetch('/api/validations');
        const data = (await res.json()) as { records: ValidationRecordSummary[] };
        const rows = data.records.map(
          (r) => `  [${r.status.padEnd(9)}] ${r.filename} (${r.schema})`
        );
        append('out', `docs/validation/ (${data.records.length} records):\n${rows.join('\n')}`);
      } catch (e: any) {
        append('err', `validations: ${e?.message || 'request failed'}`);
      }
      return;
    }

    if (line === 'files' || line.startsWith('files ')) {
      const q = line.slice(5).trim();
      try {
        const res = await fetch(`/api/files?q=${encodeURIComponent(q)}`);
        const data = await res.json();
        const preview = (data.files || []).slice(0, 20).map((f: any) => `  ${f.path}`);
        append(
          'out',
          `${data.total} matching file(s)${data.total > 20 ? ' (showing first 20)' : ''}:\n${preview.join('\n')}`
        );
      } catch (e: any) {
        append('err', `files: ${e?.message || 'request failed'}`);
      }
      return;
    }

    if (line.startsWith('read ')) {
      const p = line.slice(5).trim();
      if (!p) {
        append('err', 'read: usage: read <repo-path>');
        return;
      }
      append('out', `Opening ${p} in Repo Files view...`);
      onOpenFile(p);
      return;
    }

    // ryz dispatcher commands
    if (line === 'ryz start') {
      setRyzStarted(true);
      setSavedCwd(st.cwd);
      stateRef.current.ryzStarted = true;
      stateRef.current.savedCwd = st.cwd;
      append('out', 'ryz: session started (saved rc cwd ' + st.cwd + ')');
      return;
    }

    if (line === 'ryz stop') {
      setRyzStarted(false);
      setInShell(false);
      setWorkflow('native');
      setTarget('native');
      setCwd(st.savedCwd);
      stateRef.current.ryzStarted = false;
      stateRef.current.inShell = false;
      stateRef.current.workflow = 'native';
      stateRef.current.target = 'native';
      stateRef.current.cwd = st.savedCwd;
      append('out', 'ryz: session stopped, restored native rc (' + st.savedCwd + ')');
      return;
    }

    if (line === 'ryz status') {
      append(
        'out',
        [
          `session:   ${st.ryzStarted ? 'active' : 'inactive'}`,
          `shell:     ${st.inShell ? 'ryz shell' : 'native rc'}`,
          `workflow:  ${st.workflow}`,
          `target:    ${st.target}`,
          `cwd:       ${st.cwd}`,
          `compiler:  unconfigured (browser simulation — no native pcc / cross adapter)`,
          `identity:  Ryzova Kernel 0.1.0-dev`,
        ].join('\n')
      );
      return;
    }

    if (line === 'ryz shell') {
      if (!st.ryzStarted) {
        setRyzStarted(true);
        stateRef.current.ryzStarted = true;
      }
      setInShell(true);
      stateRef.current.inShell = true;
      append('out', `Entered ryz shell (workflow=${st.workflow}, target=${st.target}). Type "exit" to return to rc.`);
      return;
    }

    if (line === 'exit') {
      if (st.inShell) {
        setInShell(false);
        stateRef.current.inShell = false;
        append('out', 'Returned to native rc.');
      } else {
        append('out', '(already at top-level rc prompt)');
      }
      return;
    }

    if (line.startsWith('ryz env trans ')) {
      const parts = line.split(/\s+/);
      const wf = normalizeWorkflow(parts[3] || '');
      const tg = normalizeWorkflow(parts[4] || '');
      if (!wf || !tg) {
        append('err', 'usage: ryz env trans <windows|linux|macos|native> <windows|linux|macos|native>');
        return;
      }
      setWorkflow(wf);
      setTarget(tg);
      stateRef.current.workflow = wf;
      stateRef.current.target = tg;
      append('out', `workflow=${wf} target=${tg}`);
      return;
    }

    if (line.startsWith('ryz env ')) {
      const parts = line.split(/\s+/);
      const wf = normalizeWorkflow(parts[2] || '');
      if (!wf) {
        append('err', 'usage: ryz env <windows|linux|macos|native>');
        return;
      }
      setWorkflow(wf);
      setTarget(wf);
      stateRef.current.workflow = wf;
      stateRef.current.target = wf;
      append('out', `workflow=${wf} target=${wf}`);
      return;
    }

    // Parse pipeline and redirections
    const tokens = tokenize(line);
    const stages: string[][][] = [];
    let curStage: string[] = [];
    let inFile: string | null = null;
    let outFile: string | null = null;
    let appendMode = false;

    for (let i = 0; i < tokens.length; i++) {
      const t = tokens[i];
      if (t === '|') {
        stages.push([curStage]);
        curStage = [];
      } else if (t === '<') {
        inFile = tokens[++i] || '';
      } else if (t === '>' || t === '>>') {
        appendMode = t === '>>';
        outFile = tokens[++i] || '';
      } else {
        curStage.push(t);
      }
    }
    if (curStage.length) stages.push([curStage]);

    const localFs: Record<string, FsNode> = { ...st.fs };
    const localEnv: Record<string, string> = { ...st.envVars };
    let localCwd = st.cwd;
    let changedFs = false;
    let changedEnv = false;

    let pipeData = '';
    if (inFile) {
      const p = resolveVfsPath(localCwd, expandVars(inFile, st.workflow, localEnv));
      const node = localFs[p];
      if (!node || node.type !== 'file') {
        append('err', `redirect: file not found: ${p}`);
        return;
      }
      pipeData = node.content || '';
    }

    let lastErr = '';
    for (const stage of stages) {
      const res = execStage(stage[0], pipeData, st.workflow, st, localFs, localEnv, localCwd);
      if (res.changedFs) changedFs = true;
      if (res.changedEnv) changedEnv = true;
      localCwd = res.newCwd;
      pipeData = res.out;
      if (res.err) {
        lastErr = res.err;
        break;
      }
    }

    if (outFile && !lastErr) {
      const p = resolveVfsPath(localCwd, expandVars(outFile, st.workflow, localEnv));
      const prev = appendMode && localFs[p]?.type === 'file' ? localFs[p].content || '' : '';
      localFs[p] = { type: 'file', content: prev + pipeData };
      changedFs = true;
      pipeData = '';
    }

    if (changedFs) {
      setFs(localFs);
      stateRef.current.fs = localFs;
    }
    if (changedEnv) {
      setEnvVars(localEnv);
      stateRef.current.envVars = localEnv;
    }
    if (localCwd !== st.cwd) {
      setCwd(localCwd);
      stateRef.current.cwd = localCwd;
    }

    if (pipeData) append('out', pipeData.replace(/\n$/, ''));
    if (lastErr) append('err', lastErr);
  }

  function runT8Demo() {
    if (runningDemo) return;
    setRunningDemo(true);
    let idx = 0;
    const step = () => {
      if (idx >= T8_SEQUENCE.length) {
        setRunningDemo(false);
        return;
      }
      void executeLine(T8_SEQUENCE[idx]);
      idx++;
      demoTimerRef.current = window.setTimeout(step, 340);
    };
    step();
  }

  const COMPLETION_CMDS = [
    'ryz start', 'ryz stop', 'ryz status', 'ryz shell',
    'ryz env windows', 'ryz env linux', 'ryz env macos', 'ryz env native',
    'ryz env trans ', 'help', 'clear', 'exit', 'q9', 'validations',
    'files ', 'read README.md', 'cat /dev/ryzova/version',
  ];

  const matchedHistory = searchQuery
    ? history.find((h) => h.toLowerCase().includes(searchQuery.toLowerCase())) || ''
    : history[0] || '';

  function handlePaste(e: React.ClipboardEvent<HTMLInputElement>) {
    const text = e.clipboardData.getData('text');
    if (text.includes('\n') || text.includes('\r')) {
      e.preventDefault();
      const rows = text
        .split(/\r?\n/)
        .map((r) => r.trim())
        .filter(Boolean);
      if (rows.length === 1) {
        setInput((prev) => prev + rows[0]);
      } else if (rows.length > 1) {
        setPendingPaste(rows);
      }
    }
  }

  async function confirmPaste() {
    if (!pendingPaste) return;
    const batch = pendingPaste;
    setPendingPaste(null);
    for (const cmd of batch) {
      await executeLine(cmd);
    }
    inputRef.current?.focus();
  }

  function handleKeyDown(e: React.KeyboardEvent<HTMLInputElement>) {
    if (e.ctrlKey && e.key.toLowerCase() === 'l') {
      e.preventDefault();
      setLines([]);
      return;
    }
    if (e.ctrlKey && e.key.toLowerCase() === 'r') {
      e.preventDefault();
      setSearchMode(true);
      setSearchQuery('');
      return;
    }
    if (searchMode) {
      if (e.key === 'Escape') {
        e.preventDefault();
        setSearchMode(false);
        setSearchQuery('');
      } else if (e.key === 'Enter') {
        e.preventDefault();
        setSearchMode(false);
        if (matchedHistory) setInput(matchedHistory);
        setSearchQuery('');
      }
      return;
    }
    if (e.key === 'Tab') {
      e.preventDefault();
      const cur = input;
      if (!cur) return;
      const matches = [
        ...COMPLETION_CMDS.filter((c) => c.startsWith(cur)),
        ...Object.keys(stateRef.current.fs)
          .filter((p) => p.startsWith(cur.split(/\s+/).pop() || ''))
          .map((p) => {
            const parts = cur.split(/\s+/);
            parts[parts.length - 1] = p;
            return parts.join(' ');
          }),
      ];
      if (matches.length === 1) {
        setInput(matches[0]);
      } else if (matches.length > 1) {
        append('sys', 'completions: ' + matches.slice(0, 8).join('  '));
      }
      return;
    }
    if (e.key === 'Enter') {
      const cmd = input;
      setInput('');
      void executeLine(cmd);
    } else if (e.key === 'ArrowUp') {
      e.preventDefault();
      if (history.length === 0) return;
      const next = Math.min(history.length - 1, histIdx + 1);
      setHistIdx(next);
      setInput(history[next]);
    } else if (e.key === 'ArrowDown') {
      e.preventDefault();
      if (histIdx <= 0) {
        setHistIdx(-1);
        setInput('');
        return;
      }
      const next = histIdx - 1;
      setHistIdx(next);
      setInput(history[next]);
    }
  }

  return (
    <div className="flex flex-col h-full min-h-[540px] bg-[#070a0e] border border-[#1d2530] rounded-lg overflow-hidden">
      <div className="flex flex-wrap items-center justify-between gap-2 px-3 py-2 bg-[#0d1218] border-b border-[#1d2530] font-mono text-xs">
        <div className="flex items-center gap-3 text-[#9fb0c4]">
          <span className="inline-flex items-center gap-1.5 text-cyan-300">
            <TerminalIcon className="w-3.5 h-3.5" />
            {inShell ? 'ryz shell' : 'rc'}
          </span>
          <span className="text-[#4f6075]">|</span>
          <span>wf={workflow}</span>
          <span>target={target}</span>
          <span className="hidden sm:inline text-[#6e8199]">{cwd}</span>
        </div>
        <div className="flex items-center gap-2">
          <button
            type="button"
            onClick={runT8Demo}
            disabled={runningDemo}
            className="inline-flex items-center gap-1.5 px-2.5 py-1 rounded bg-cyan-500/15 border border-cyan-500/40 text-cyan-200 hover:bg-cyan-500/25 disabled:opacity-50 cursor-pointer"
          >
            <Play className="w-3 h-3" />
            {runningDemo ? 'Running T8…' : 'Run T8 Demo'}
          </button>
          <button
            type="button"
            onClick={resetSession}
            className="inline-flex items-center gap-1 px-2 py-1 rounded bg-[#151c26] border border-[#263242] text-[#c4d0de] hover:bg-[#1c2633] cursor-pointer"
          >
            <RotateCcw className="w-3 h-3" />
            Reset
          </button>
        </div>
      </div>

      <div
        className="flex-1 overflow-y-auto p-4 font-mono text-[13px] leading-relaxed cursor-text"
        onClick={() => inputRef.current?.focus()}
      >
        {lines.map((l) => (
          <div key={l.id} className="whitespace-pre-wrap break-words mb-1">
            {l.kind === 'cmd' && (
              <div>
                <span className="text-cyan-400">{l.prompt}</span>
                <span className="text-[#f0f6fc]">{l.text}</span>
              </div>
            )}
            {l.kind === 'out' && <div className="text-[#c9d4e0]">{l.text}</div>}
            {l.kind === 'err' && <div className="text-rose-400">{l.text}</div>}
            {l.kind === 'sys' && <div className="text-[#72849a]">{l.text}</div>}
          </div>
        ))}

        {pendingPaste && (
          <div className="my-2 p-2.5 rounded border border-amber-500/40 bg-amber-500/10 font-mono text-xs text-amber-200 space-y-2">
            <div>
              Multiline paste detected ({pendingPaste.length} commands). Confirm before execution (Q1 safety gate):
            </div>
            <pre className="p-2 rounded bg-[#070a0e] text-[#c9d4e0] text-[11px] overflow-x-auto max-h-28">
              {pendingPaste.join('\n')}
            </pre>
            <div className="flex gap-2">
              <button
                type="button"
                onClick={() => void confirmPaste()}
                className="px-2.5 py-1 rounded bg-emerald-500/20 border border-emerald-500/40 text-emerald-200 hover:bg-emerald-500/30 cursor-pointer"
              >
                Run {pendingPaste.length} lines
              </button>
              <button
                type="button"
                onClick={() => {
                  setPendingPaste(null);
                  append('sys', 'Multiline paste cancelled (0 commands executed).');
                }}
                className="px-2.5 py-1 rounded bg-[#151c26] border border-[#2a3647] text-[#c4d0de] hover:bg-[#1c2633] cursor-pointer"
              >
                Cancel
              </button>
            </div>
          </div>
        )}

        <div className="flex items-center gap-0 mt-1">
          <span className="text-cyan-400 whitespace-pre shrink-0">
            {searchMode ? `(reverse-i-search)'${searchQuery}': ` : currentPrompt()}
          </span>
          <input
            ref={inputRef}
            type="text"
            value={searchMode ? searchQuery : input}
            onChange={(e) => (searchMode ? setSearchQuery(e.target.value) : setInput(e.target.value))}
            onKeyDown={handleKeyDown}
            onPaste={handlePaste}
            spellCheck={false}
            autoComplete="off"
            autoFocus
            aria-label="Terminal command input"
            className="flex-1 bg-transparent text-[#f0f6fc] outline-none caret-cyan-400 font-mono text-[13px]"
          />
        </div>
        {searchMode && (
          <div className="mt-1 text-[11px] text-[#7c90a8]">
            match: <span className="text-cyan-200">{matchedHistory || '(none)'}</span> · Enter to load · Esc to cancel
          </div>
        )}
        <div ref={endRef} />
      </div>

      <div className="flex flex-wrap gap-2 px-3 py-2 bg-[#0b0f14] border-t border-[#1d2530] font-mono text-[11px] text-[#7a8ca3]">
        <span className="text-[#54657a]">Quick:</span>
        {['help', 'ryz status', 'cat /dev/ryzova/version', 'q9', 'validations', 'files driver'].map((cmd) => (
          <button
            key={cmd}
            type="button"
            onClick={() => void executeLine(cmd)}
            className="px-2 py-0.5 rounded bg-[#131922] border border-[#222d3c] text-[#b4c3d4] hover:border-cyan-500/40 hover:text-cyan-200 cursor-pointer"
          >
            {cmd}
          </button>
        ))}
      </div>
    </div>
  );
}
