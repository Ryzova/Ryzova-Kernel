import { useEffect, useState } from 'react';
import { ShieldCheck } from 'lucide-react';
import type { ValidationRecordSummary, W6Case } from '../types';

export default function ValidationsView() {
  const [records, setRecords] = useState<ValidationRecordSummary[]>([]);
  const [selected, setSelected] = useState<string>('');
  const [detail, setDetail] = useState<any>(null);
  const [loading, setLoading] = useState(true);

  useEffect(() => {
    fetch('/api/validations')
      .then((r) => r.json())
      .then((d: { records: ValidationRecordSummary[] }) => {
        const list = d.records || [];
        setRecords(list);
        const w6 = list.find((r) => r.filename === 'compact-windows-w6-native.json') || list[0];
        if (w6) setSelected(w6.filename);
      })
      .finally(() => setLoading(false));
  }, []);

  useEffect(() => {
    if (!selected) return;
    setDetail(null);
    fetch(`/api/validations/${encodeURIComponent(selected)}`)
      .then((r) => r.json())
      .then((d) => setDetail(d.data));
  }, [selected]);

  if (loading) {
    return <div className="p-6 font-mono text-xs text-[#8092a8]">Loading docs/validation/*.json…</div>;
  }

  const w6Cases: W6Case[] | null =
    detail?.cases && typeof detail.cases === 'object'
      ? Object.entries(detail.cases).map(([name, val]: [string, any]) => ({
          name,
          ...(val || {}),
        }))
      : null;

  return (
    <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
      <div className="lg:col-span-4 space-y-1.5 max-h-[640px] overflow-y-auto pr-1">
        <div className="font-mono text-[11px] uppercase tracking-wider text-[#6e8199] px-1 mb-2">
          docs/validation/ ({records.length} records)
        </div>
        {records.map((r) => {
          const active = r.filename === selected;
          return (
            <button
              key={r.filename}
              type="button"
              onClick={() => setSelected(r.filename)}
              className={`w-full text-left p-2.5 rounded border font-mono text-xs cursor-pointer ${
                active
                  ? 'bg-[#121a24] border-cyan-500/50 text-[#e6edf3]'
                  : 'bg-[#0b0f14] border-[#1d2530] text-[#9cb0c5] hover:border-[#2d3b4e]'
              }`}
            >
              <div className="flex items-center justify-between gap-2">
                <span className="truncate">{r.filename}</span>
                <span className="text-[10px] uppercase text-cyan-300 shrink-0">{r.status}</span>
              </div>
              <div className="text-[11px] text-[#6d8098] mt-1 truncate">{r.schema}</div>
            </button>
          );
        })}
      </div>

      <div className="lg:col-span-8 space-y-4">
        {!detail ? (
          <div className="p-6 font-mono text-xs text-[#8092a8]">Loading {selected}…</div>
        ) : (
          <>
            <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14]">
              <div className="flex items-center gap-2 font-mono text-sm font-semibold text-[#f0f6fc]">
                <ShieldCheck className="w-4 h-4 text-cyan-400" />
                {selected}
              </div>
              <div className="mt-2 flex flex-wrap gap-x-4 gap-y-1 font-mono text-[11px] text-[#7e91a8]">
                {detail.schema && <span>schema: {detail.schema}</span>}
                {detail.source_commit && <span>commit: {String(detail.source_commit).slice(0, 12)}</span>}
                {detail.kernel_sha256 && <span>kernel: {String(detail.kernel_sha256).slice(0, 12)}…</span>}
                {typeof detail.native_amd64_qemu_qualified === 'boolean' && (
                  <span>
                    native_amd64_qemu_qualified:{' '}
                    <strong className={detail.native_amd64_qemu_qualified ? 'text-emerald-300' : 'text-amber-300'}>
                      {String(detail.native_amd64_qemu_qualified)}
                    </strong>
                  </span>
                )}
              </div>
            </div>

            {w6Cases && (
              <div className="overflow-x-auto rounded border border-[#1d2530] bg-[#0b0f14]">
                <table className="w-full font-mono text-xs text-left">
                  <thead className="bg-[#10161f] text-[#8396ad] border-b border-[#1d2530]">
                    <tr>
                      <th className="px-3 py-2">Fixture Case</th>
                      <th className="px-3 py-2">Stop</th>
                      <th className="px-3 py-2">Status</th>
                      <th className="px-3 py-2">Steps</th>
                      <th className="px-3 py-2">Guest / Owned</th>
                      <th className="px-3 py-2">API Calls</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#18202b]">
                    {w6Cases.map((c) => (
                      <tr key={c.name} className="text-[#c9d4e0]">
                        <td className="px-3 py-2 font-semibold text-cyan-200">{c.name}</td>
                        <td className="px-3 py-2">
                          <span className={c.stop === 'ok' ? 'text-emerald-300' : 'text-amber-300'}>
                            {c.stop || (c.admission ? 'admission-rejected' : '-')}
                          </span>
                        </td>
                        <td className="px-3 py-2">{c.status}</td>
                        <td className="px-3 py-2">{c.steps ?? '-'}</td>
                        <td className="px-3 py-2 text-[#8fa2b8]">
                          {c.guest ? `${Math.round(c.guest / 1024)}K` : '-'} /{' '}
                          {c.owned ? `${Math.round(c.owned / 1024)}K` : '-'}
                        </td>
                        <td className="px-3 py-2 text-[11px] text-[#8fa2b8]">
                          {c.calls ? Object.keys(c.calls).join(', ') : '-'}
                        </td>
                      </tr>
                    ))}
                  </tbody>
                </table>
              </div>
            )}

            <div className="rounded border border-[#1d2530] bg-[#070a0e] overflow-hidden">
              <div className="px-3 py-1.5 bg-[#0f151d] border-b border-[#1d2530] font-mono text-[11px] text-[#7a8ca3]">
                Raw JSON
              </div>
              <pre className="p-3 font-mono text-[11px] text-[#b9c6d6] overflow-x-auto max-h-[360px]">
                {JSON.stringify(detail, null, 2)}
              </pre>
            </div>
          </>
        )}
      </div>
    </div>
  );
}
