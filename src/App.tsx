import { useEffect, useState } from 'react';
import { Activity, Cpu, FolderTree, Info, ShieldCheck, Terminal as TerminalIcon } from 'lucide-react';
import type { OverviewData } from './types';
import TerminalView from './components/TerminalView';
import Q9View from './components/Q9View';
import ValidationsView from './components/ValidationsView';
import FilesView from './components/FilesView';
import FoundationsView from './components/FoundationsView';

type Tab = 'terminal' | 'foundations' | 'q9' | 'validations' | 'files';

export default function App() {
  const [tab, setTab] = useState<Tab>('terminal');
  const [overview, setOverview] = useState<OverviewData | null>(null);
  const [fileToOpen, setFileToOpen] = useState<string | null>(null);

  useEffect(() => {
    fetch('/api/overview')
      .then((r) => r.json())
      .then((d: OverviewData) => setOverview(d))
      .catch(() => {});
  }, []);

  function openRepoFile(repoPath: string) {
    setFileToOpen(repoPath);
    setTab('files');
  }

  const tabs: { id: Tab; label: string; icon: React.ReactNode }[] = [
    { id: 'terminal', label: 'T4 Terminal', icon: <TerminalIcon className="w-3.5 h-3.5" /> },
    { id: 'foundations', label: 'Foundations Lab', icon: <Cpu className="w-3.5 h-3.5" /> },
    { id: 'q9', label: 'Q9 Evidence', icon: <Activity className="w-3.5 h-3.5" /> },
    { id: 'validations', label: 'Validations', icon: <ShieldCheck className="w-3.5 h-3.5" /> },
    { id: 'files', label: 'Repo Files', icon: <FolderTree className="w-3.5 h-3.5" /> },
  ];

  return (
    <div className="min-h-screen bg-[#080b10] text-[#e6edf3] flex flex-col">
      <header className="border-b border-[#1b232e] bg-[#0b0f14]">
        <div className="max-w-7xl mx-auto px-4 py-3 flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="w-7 h-7 rounded bg-cyan-500/15 border border-cyan-500/40 flex items-center justify-center font-mono text-xs font-bold text-cyan-300">
              #Z
            </div>
            <div>
              <h1 className="font-mono text-sm font-semibold text-[#f0f6fc] leading-tight">
                {overview?.kernelIdentity || 'Ryzova Kernel 0.1.0-dev'}
              </h1>
              <div className="font-mono text-[11px] text-[#73869e]">
                9front/Plan 9 OS kernel repository · browser companion console (not a booted kernel)
              </div>
            </div>
          </div>

          {overview && (
            <div className="flex flex-wrap gap-3 font-mono text-[11px] text-[#8396ad]">
              <span>{overview.counts.workflows} workflows</span>
              <span>{overview.counts.docs} docs</span>
              <span>{overview.counts.validationRecords} validations</span>
              <span>{overview.counts.q9EvidenceFiles} Q9 sets</span>
            </div>
          )}
        </div>

        <div className="max-w-7xl mx-auto px-4 flex flex-wrap items-center justify-between gap-2 pb-2">
          <nav className="flex flex-wrap gap-1">
            {tabs.map((t) => (
              <button
                key={t.id}
                type="button"
                onClick={() => setTab(t.id)}
                className={`inline-flex items-center gap-1.5 px-3 py-1.5 rounded font-mono text-xs border transition cursor-pointer ${
                  tab === t.id
                    ? 'bg-cyan-500/15 border-cyan-500/40 text-cyan-200'
                    : 'bg-transparent border-transparent text-[#8b9eb5] hover:bg-[#121922] hover:text-[#e6edf3]'
                }`}
              >
                {t.icon}
                {t.label}
              </button>
            ))}
          </nav>

          <div className="inline-flex items-center gap-1.5 font-mono text-[11px] text-amber-300/90 bg-amber-500/10 border border-amber-500/25 px-2.5 py-1 rounded">
            <Info className="w-3.5 h-3.5 shrink-0" />
            <span>Node.js preview only — no Plan 9 mk toolchain or QEMU</span>
          </div>
        </div>
      </header>

      <main className="flex-1 max-w-7xl w-full mx-auto px-4 py-4">
        {tab === 'terminal' && <TerminalView onOpenFile={openRepoFile} />}
        {tab === 'foundations' && <FoundationsView onOpenFile={openRepoFile} />}
        {tab === 'q9' && <Q9View />}
        {tab === 'validations' && <ValidationsView />}
        {tab === 'files' && <FilesView initialPath={fileToOpen} />}
      </main>
    </div>
  );
}
