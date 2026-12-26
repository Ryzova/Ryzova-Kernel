import { useEffect, useState } from 'react';
import ReactMarkdown from 'react-markdown';
import remarkGfm from 'remark-gfm';
import { FileText, Search } from 'lucide-react';
import type { FileEntry } from '../types';

const GROUPS = ['all', 'root', 'docs', 'drivers', 'terminal', 'kernel-api', 'workflows', 'examples'] as const;

interface Props {
  initialPath?: string | null;
}

export default function FilesView({ initialPath }: Props) {
  const [query, setQuery] = useState('');
  const [group, setGroup] = useState<(typeof GROUPS)[number]>('all');
  const [files, setFiles] = useState<FileEntry[]>([]);
  const [selectedPath, setSelectedPath] = useState<string>(initialPath || 'README.md');
  const [content, setContent] = useState<string>('');
  const [fileExt, setFileExt] = useState<string>('.md');
  const [loadingFile, setLoadingFile] = useState(false);
  const [fileError, setFileError] = useState<string | null>(null);

  useEffect(() => {
    if (initialPath) setSelectedPath(initialPath);
  }, [initialPath]);

  useEffect(() => {
    const ctrl = new AbortController();
    fetch(`/api/files?group=${encodeURIComponent(group)}&q=${encodeURIComponent(query)}`, {
      signal: ctrl.signal,
    })
      .then((r) => r.json())
      .then((d: { files: FileEntry[] }) => setFiles(d.files || []))
      .catch(() => {});
    return () => ctrl.abort();
  }, [group, query]);

  useEffect(() => {
    if (!selectedPath) return;
    setLoadingFile(true);
    setFileError(null);
    fetch(`/api/file?path=${encodeURIComponent(selectedPath)}`)
      .then(async (r) => {
        if (!r.ok) {
          const err = await r.json().catch(() => ({ error: 'Failed to load file' }));
          throw new Error(err.error || `HTTP ${r.status}`);
        }
        return r.json();
      })
      .then((d: { content: string; ext: string }) => {
        setContent(d.content);
        setFileExt(d.ext || '');
      })
      .catch((e: Error) => {
        setFileError(e.message);
        setContent('');
      })
      .finally(() => setLoadingFile(false));
  }, [selectedPath]);

  return (
    <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
      <div className="lg:col-span-4 flex flex-col gap-2">
        <div className="relative">
          <Search className="w-3.5 h-3.5 text-[#66788e] absolute left-2.5 top-2.5" />
          <input
            type="text"
            value={query}
            onChange={(e) => setQuery(e.target.value)}
            placeholder="Filter docs, workflows, examples…"
            className="w-full pl-8 pr-3 py-1.5 rounded bg-[#0b0f14] border border-[#1d2530] font-mono text-xs text-[#e6edf3] placeholder-[#5a6c82] outline-none focus:border-cyan-500/50"
          />
        </div>

        <div className="flex flex-wrap gap-1">
          {GROUPS.map((g) => (
            <button
              key={g}
              type="button"
              onClick={() => setGroup(g)}
              className={`px-2 py-0.5 rounded font-mono text-[10px] border cursor-pointer ${
                group === g
                  ? 'bg-cyan-500/15 border-cyan-500/50 text-cyan-200'
                  : 'bg-[#0b0f14] border-[#1d2530] text-[#7e91a8] hover:text-[#c4d0de]'
              }`}
            >
              {g}
            </button>
          ))}
        </div>

        <div className="border border-[#1d2530] rounded bg-[#0b0f14] max-h-[560px] overflow-y-auto divide-y divide-[#161e28]">
          {files.map((f) => {
            const active = f.path === selectedPath;
            return (
              <button
                key={f.path}
                type="button"
                onClick={() => setSelectedPath(f.path)}
                className={`w-full text-left px-3 py-2 font-mono text-[11px] cursor-pointer ${
                  active ? 'bg-[#121c27] text-cyan-200' : 'text-[#a3b4c7] hover:bg-[#10161e]'
                }`}
              >
                <div className="truncate">{f.path}</div>
                <div className="text-[10px] text-[#60738a] mt-0.5">
                  {f.group} · {(f.size / 1024).toFixed(1)} KB
                </div>
              </button>
            );
          })}
          {files.length === 0 && (
            <div className="p-4 font-mono text-xs text-[#64768d]">No matching files.</div>
          )}
        </div>
      </div>

      <div className="lg:col-span-8 border border-[#1d2530] rounded bg-[#0b0f14] overflow-hidden flex flex-col max-h-[650px]">
        <div className="flex items-center gap-2 px-3 py-2 bg-[#0f151d] border-b border-[#1d2530] font-mono text-xs text-[#c9d4e0]">
          <FileText className="w-3.5 h-3.5 text-cyan-400 shrink-0" />
          <span className="truncate">{selectedPath}</span>
        </div>

        <div className="flex-1 overflow-y-auto p-5">
          {loadingFile ? (
            <div className="font-mono text-xs text-[#7d8fa6]">Loading {selectedPath}…</div>
          ) : fileError ? (
            <div className="font-mono text-xs text-rose-400">{fileError}</div>
          ) : fileExt.toLowerCase() === '.md' ? (
            <article className="md-prose max-w-none">
              <ReactMarkdown remarkPlugins={[remarkGfm]}>{content}</ReactMarkdown>
            </article>
          ) : (
            <pre className="font-mono text-[12px] leading-relaxed text-[#c9d4e0] whitespace-pre-wrap break-words">
              {content}
            </pre>
          )}
        </div>
      </div>
    </div>
  );
}
