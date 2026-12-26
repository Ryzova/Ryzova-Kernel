import { useEffect, useState } from 'react';
import { Activity, AlertTriangle, CheckCircle2 } from 'lucide-react';
import type { Q9EvidenceFile } from '../types';

export default function Q9View() {
  const [files, setFiles] = useState<Q9EvidenceFile[]>([]);
  const [selected, setSelected] = useState<string>('');
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    fetch('/api/q9')
      .then((r) => r.json())
      .then((d: { files: Q9EvidenceFile[] }) => {
        const list = d.files || [];
        setFiles(list);
        const preferred = list.find((f) => f.filename === '49035769623-paired-and-pr.json') || list[0];
        if (preferred) setSelected(preferred.filename);
      })
      .catch((e) => setError(String(e?.message || 'Failed to load Q9 evidence')))
      .finally(() => setLoading(false));
  }, []);

  if (loading) {
    return <div className="p-6 font-mono text-xs text-[#8092a8]">Loading docs/evidence/q9/*.json…</div>;
  }
  if (error) {
    return <div className="p-6 font-mono text-xs text-rose-400">{error}</div>;
  }

  const current = files.find((f) => f.filename === selected) || files[0];

  return (
    <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
      <div className="lg:col-span-4 space-y-2">
        <div className="font-mono text-[11px] uppercase tracking-wider text-[#6e8199] px-1">
          docs/evidence/q9/ ({files.length} files)
        </div>
        {files.map((f) => {
          const active = current?.filename === f.filename;
          const ok = f.verdict === 'within-budget';
          return (
            <button
              key={f.filename}
              type="button"
              onClick={() => setSelected(f.filename)}
              className={`w-full text-left p-3 rounded border font-mono text-xs transition cursor-pointer ${
                active
                  ? 'bg-[#121a24] border-cyan-500/50 text-[#e6edf3]'
                  : 'bg-[#0b0f14] border-[#1d2530] text-[#9cb0c5] hover:border-[#2d3b4e]'
              }`}
            >
              <div className="flex items-start justify-between gap-2">
                <span className="font-semibold leading-snug">{f.title}</span>
                {ok ? (
                  <CheckCircle2 className="w-4 h-4 text-emerald-400 shrink-0 mt-0.5" />
                ) : (
                  <AlertTriangle className="w-4 h-4 text-amber-400 shrink-0 mt-0.5" />
                )}
              </div>
              <div className="mt-1.5 text-[11px] text-[#708299]">
                {f.filename} · {f.totalTrials} trials
              </div>
            </button>
          );
        })}
      </div>

      <div className="lg:col-span-8 space-y-4">
        {current ? (
          <>
            <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14]">
              <div className="flex flex-wrap items-center justify-between gap-2">
                <h2 className="font-mono text-sm font-semibold text-[#f0f6fc] flex items-center gap-2">
                  <Activity className="w-4 h-4 text-cyan-400" />
                  {current.title}
                </h2>
                <span
                  className={`font-mono text-[11px] px-2 py-0.5 rounded border ${
                    current.verdict === 'within-budget'
                      ? 'bg-emerald-500/10 border-emerald-500/40 text-emerald-300'
                      : 'bg-amber-500/10 border-amber-500/40 text-amber-300'
                  }`}
                >
                  {current.verdict}
                </span>
              </div>
              {current.notes && <p className="mt-2 text-xs text-[#9cb0c5]">{current.notes}</p>}
              <div className="mt-3 flex flex-wrap gap-4 font-mono text-[11px] text-[#73869e]">
                {current.runId && <span>run_id: {current.runId}</span>}
                <span>runs: {current.runsCount}</span>
                <span>trials: {current.totalTrials}</span>
                <span>p95 budget: {current.limitP95Ms} ms</span>
                {current.sourceRevision && <span>rev: {String(current.sourceRevision).slice(0, 12)}</span>}
              </div>
            </div>

            <div className="overflow-x-auto rounded border border-[#1d2530] bg-[#0b0f14]">
              <table className="w-full font-mono text-xs text-left">
                <thead className="bg-[#10161f] text-[#8396ad] border-b border-[#1d2530]">
                  <tr>
                    <th className="px-3 py-2">Profile</th>
                    <th className="px-3 py-2">Trials</th>
                    <th className="px-3 py-2">Min / Med / p95 / Max (ms)</th>
                    <th className="px-3 py-2">Max CPU (s)</th>
                    <th className="px-3 py-2">Budget</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-[#18202b]">
                  {current.profiles.map((p) => {
                    const maxBar = Math.max(p.budgetMs, p.maxMs, 1);
                    const p95Pct = Math.min(100, (p.p95Ms / maxBar) * 100);
                    const budgetPct = Math.min(100, (p.budgetMs / maxBar) * 100);
                    return (
                      <tr key={p.profile} className="text-[#c9d4e0]">
                        <td className="px-3 py-2.5 font-semibold text-cyan-200">{p.profile}</td>
                        <td className="px-3 py-2.5">
                          {p.passedCount}/{p.count}
                        </td>
                        <td className="px-3 py-2.5">
                          <div>
                            {p.minMs} / {p.medianMs} /{' '}
                            <span className={p.passedLatencyBudget ? 'text-emerald-300' : 'text-amber-300'}>
                              {p.p95Ms}
                            </span>{' '}
                            / {p.maxMs}
                          </div>
                          <div className="relative mt-1.5 h-2 bg-[#161e29] rounded overflow-hidden">
                            <div
                              className={`h-full ${p.passedLatencyBudget ? 'bg-cyan-500/70' : 'bg-amber-500/80'}`}
                              style={{ width: `${p95Pct}%` }}
                            />
                            <div
                              className="absolute top-0 bottom-0 w-px bg-rose-400"
                              style={{ left: `${budgetPct}%` }}
                              title={`Budget: ${p.budgetMs} ms`}
                            />
                          </div>
                        </td>
                        <td className="px-3 py-2.5">
                          {p.maxCpuS}s <span className="text-[#697b91]">/ {p.cpuBudgetS}s</span>
                        </td>
                        <td className="px-3 py-2.5">
                          {p.passedLatencyBudget && p.passedCpuBudget ? (
                            <span className="text-emerald-300">PASS</span>
                          ) : (
                            <span className="text-amber-300">EXCEEDED</span>
                          )}
                        </td>
                      </tr>
                    );
                  })}
                </tbody>
              </table>
            </div>

            {current.boots.length > 0 && (
              <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14]">
                <div className="font-mono text-xs font-semibold text-[#e6edf3] mb-2">
                  Cold boot trials (launch → term% prompt)
                </div>
                <div className="grid grid-cols-1 sm:grid-cols-2 gap-2 font-mono text-[11px]">
                  {current.boots.map((b, i) => (
                    <div key={i} className="p-2.5 rounded border border-[#1c2633] bg-[#0f151d]">
                      <div className="flex justify-between text-[#d4dfec]">
                        <span>Trial {b.trial}</span>
                        <span className={b.passed ? 'text-emerald-300' : 'text-rose-400'}>
                          {(b.elapsedMs / 1000).toFixed(2)}s
                        </span>
                      </div>
                      <div className="mt-1 text-[#70839b]">
                        CPUs: {b.hostCpus} · RSS: {Math.round(b.vmRssBytes / (1024 * 1024))} MiB
                      </div>
                    </div>
                  ))}
                </div>
              </div>
            )}
          </>
        ) : (
          <div className="p-6 font-mono text-xs text-[#708299]">No Q9 evidence files found.</div>
        )}
      </div>
    </div>
  );
}
