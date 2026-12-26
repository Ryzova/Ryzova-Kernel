import fs from 'fs';
import path from 'path';
import express from 'express';
import { createServer as createViteServer } from 'vite';

const ROOT = process.cwd();
const PORT = 3000;

const ALLOWED_ROOTS = ['docs', '.github/workflows', 'examples', 'ryzova-foundations'];
const ALLOWED_TOP_FILES = new Set([
  'README.md',
  'LICENSE.md',
  'COMMERCIAL-LICENSING.md',
  'CONTRIBUTING.md',
  'SECURITY.md',
  'TRADEMARKS.md',
]);

function safeResolveRepoPath(relPath: string): string | null {
  if (!relPath || typeof relPath !== 'string' || relPath.includes('\0')) return null;
  const normalized = path.posix.normalize(relPath.replace(/\\/g, '/')).replace(/^\/+/, '');
  if (normalized.startsWith('..') || path.isAbsolute(normalized)) return null;

  const isTopFile = ALLOWED_TOP_FILES.has(normalized);
  const inAllowedRoot = ALLOWED_ROOTS.some(
    (root) => normalized === root || normalized.startsWith(root + '/')
  );
  if (!isTopFile && !inAllowedRoot) return null;

  const fullPath = path.resolve(ROOT, normalized);
  const relCheck = path.relative(ROOT, fullPath);
  if (relCheck.startsWith('..') || path.isAbsolute(relCheck)) return null;
  if (!fs.existsSync(fullPath) || !fs.statSync(fullPath).isFile()) return null;
  return fullPath;
}

function walkFiles(dirRel: string, maxFiles = 500): { rel: string; size: number }[] {
  const full = path.join(ROOT, dirRel);
  if (!fs.existsSync(full)) return [];
  const results: { rel: string; size: number }[] = [];

  function recurse(cur: string) {
    if (results.length >= maxFiles) return;
    let entries: fs.Dirent[];
    try {
      entries = fs.readdirSync(cur, { withFileTypes: true });
    } catch {
      return;
    }
    entries.sort((a, b) => a.name.localeCompare(b.name));
    for (const entry of entries) {
      if (results.length >= maxFiles) return;
      const entryPath = path.join(cur, entry.name);
      if (entry.isDirectory()) {
        recurse(entryPath);
      } else if (entry.isFile()) {
        const st = fs.statSync(entryPath);
        results.push({
          rel: path.relative(ROOT, entryPath).replace(/\\/g, '/'),
          size: st.size,
        });
      }
    }
  }

  recurse(full);
  return results;
}

function readJsonSafe<T = any>(relPath: string): T | null {
  try {
    const full = path.join(ROOT, relPath);
    if (!fs.existsSync(full)) return null;
    return JSON.parse(fs.readFileSync(full, 'utf8')) as T;
  } catch {
    return null;
  }
}

function percentileNearestRank(sorted: number[], p: number): number {
  if (sorted.length === 0) return 0;
  const rank = Math.ceil((p / 100) * sorted.length);
  const idx = Math.max(0, Math.min(sorted.length - 1, rank - 1));
  return sorted[idx];
}

function median(sorted: number[]): number {
  if (sorted.length === 0) return 0;
  const mid = Math.floor(sorted.length / 2);
  if (sorted.length % 2 === 1) return sorted[mid];
  return (sorted[mid - 1] + sorted[mid]) / 2;
}

function computeProfileStats(trials: any[], limitP95Ms: number) {
  const byProfile = new Map<string, any[]>();
  for (const t of trials) {
    const p = String(t.profile || 'unknown');
    if (p.startsWith('diagnostic-')) continue;
    const arr = byProfile.get(p) || [];
    arr.push(t);
    byProfile.set(p, arr);
  }

  const order = ['linux', 'windows', 'macos'];
  const keys = Array.from(byProfile.keys()).sort((a, b) => {
    const ia = order.indexOf(a);
    const ib = order.indexOf(b);
    if (ia !== -1 && ib !== -1) return ia - ib;
    if (ia !== -1) return -1;
    if (ib !== -1) return 1;
    return a.localeCompare(b);
  });

  return keys.map((profile) => {
    const rows = byProfile.get(profile) || [];
    const msVals = rows.map((r) => Number(r.elapsed_ns || 0) / 1e6);
    const cpuVals = rows.map((r) => Number(r.cpu_seconds || 0));
    const sortedMs = [...msVals].sort((a, b) => a - b);
    const sortedCpu = [...cpuVals].sort((a, b) => a - b);
    const passedCount = rows.filter((r) => r.passed !== false).length;

    let totalWriteBytes = 0;
    let firstRss: number | null = null;
    let lastRss: number | null = null;
    for (const r of rows) {
      const wb = Number(r.before?.write_bytes ?? 0);
      const wa = Number(r.after?.write_bytes ?? 0);
      if (wa >= wb) totalWriteBytes += wa - wb;
      if (typeof r.before?.VmRSS_bytes === 'number' && firstRss === null) {
        firstRss = r.before.VmRSS_bytes;
      }
      if (typeof r.after?.VmRSS_bytes === 'number') {
        lastRss = r.after.VmRSS_bytes;
      }
    }

    const p95Ms = percentileNearestRank(sortedMs, 95);
    const maxCpuS = sortedCpu.length ? sortedCpu[sortedCpu.length - 1] : 0;

    return {
      profile,
      count: rows.length,
      passedCount,
      minMs: Math.round(sortedMs[0] || 0),
      medianMs: Math.round(median(sortedMs)),
      p95Ms: Math.round(p95Ms),
      maxMs: Math.round(sortedMs[sortedMs.length - 1] || 0),
      medianCpuS: Number(median(sortedCpu).toFixed(2)),
      maxCpuS: Number(maxCpuS.toFixed(2)),
      totalWriteBytes,
      rssDeltaBytes: firstRss !== null && lastRss !== null ? lastRss - firstRss : 0,
      budgetMs: limitP95Ms,
      cpuBudgetS: 8,
      passedLatencyBudget: p95Ms <= limitP95Ms,
      passedCpuBudget: maxCpuS <= 8,
      samplesMs: msVals.map((v) => Math.round(v)),
      samplesCpuS: cpuVals.map((v) => Number(v.toFixed(2))),
    };
  });
}

function loadQ9EvidenceFiles() {
  const dir = path.join(ROOT, 'docs/evidence/q9');
  if (!fs.existsSync(dir)) return [];
  const files = fs.readdirSync(dir).filter((f) => f.endsWith('.json')).sort();
  const output: any[] = [];

  for (const filename of files) {
    const raw = readJsonSafe(`docs/evidence/q9/${filename}`);
    if (!raw) continue;
    const limitP95Ms = raw.limit_p95_ns ? Number(raw.limit_p95_ns) / 1e6 : 5000;

    let allTrials: any[] = [];
    let runsCount = 1;
    let boots: any[] = [];
    let verdict = String(raw.verdict || 'recorded');
    let title = filename.replace(/\.json$/, '');
    let notes = '';

    if (filename === '49035769623-paired-and-pr.json' && Array.isArray(raw.runs)) {
      title = 'Paired Multi-Target jq Runs (Run 49035769623)';
      runsCount = raw.runs.length;
      allTrials = raw.runs.flatMap((r: any) => (Array.isArray(r.trials) ? r.trials : []));
      const allPass = allTrials.every((t) => t.passed !== false);
      const profiles = computeProfileStats(allTrials, limitP95Ms);
      const allWithinBudget = profiles.every((p) => p.passedLatencyBudget && p.passedCpuBudget);
      verdict = allPass && allWithinBudget ? 'within-budget' : 'mixed';
      notes = '3 paired QEMU runs (90 trials each) comparing Linux, Windows PE, and macOS Mach-O jq profiles.';
      output.push({
        filename,
        title,
        runId: 49035769623,
        jobId: raw.runs[0]?.job_id,
        sourceRevision: raw.runs[0]?.source,
        verdict,
        limitP95Ms,
        runsCount,
        totalTrials: allTrials.length,
        profiles,
        boots: [],
        notes,
      });
      continue;
    }

    if (Array.isArray(raw.samples)) {
      allTrials = raw.samples;
      if (Array.isArray(raw.boots)) {
        boots = raw.boots.map((b: any) => ({
          trial: b.trial ?? 0,
          elapsedMs: Math.round(Number(b.elapsed_ns || 0) / 1e6),
          passed: Boolean(b.passed),
          qemu: String(b.qemu || ''),
          hostKernel: String(b.host_kernel || ''),
          hostCpus: Number(b.host_cpus || 0),
          vmRssBytes: Number(b.host_at_prompt?.VmRSS_bytes || 0),
          loadavg: Array.isArray(b.loadavg) ? b.loadavg : [],
        }));
      }
      const profiles = computeProfileStats(allTrials, limitP95Ms);
      if (filename.startsWith('48939776738')) {
        title = 'Initial jq Run — Budget Exceeded (Run 48939776738)';
        notes = 'Retained failure record: Linux jq elapsed ~8.6s p95 exceeded the 5.0s Q9 engineering budget.';
      } else if (filename.startsWith('48988200354')) {
        title = 'Cold Boots + Warm jq Samples (Run 48988200354)';
        verdict = profiles.every((p) => p.passedLatencyBudget) ? 'within-budget' : 'over-budget';
        notes = 'Includes cold boot launch-to-term% timing trials (120s budget) alongside warm jq runs.';
      }
      output.push({
        filename,
        title,
        runId: raw.run_id,
        jobId: raw.job_id,
        sourceRevision: raw.source_revision || raw.pr_head,
        verdict,
        limitP95Ms,
        runsCount: 1,
        totalTrials: allTrials.filter((t) => !String(t.profile || '').startsWith('diagnostic-')).length,
        profiles,
        boots,
        notes,
      });
      continue;
    }

    if (Array.isArray(raw.runs)) {
      title = `Comparative jq Runs (${raw.workload || 'jq'})`;
      runsCount = raw.runs.length;
      const flat = raw.runs.flatMap((r: any) => (Array.isArray(r.samples) ? r.samples : []));
      const profiles = computeProfileStats(flat, limitP95Ms);
      output.push({
        filename,
        title,
        runId: raw.runs[0]?.run_id,
        verdict: 'recorded',
        limitP95Ms,
        runsCount,
        totalTrials: flat.length,
        profiles,
        boots: [],
        notes: `Recorded runs: ${raw.runs.map((r: any) => r.run_id || r.label || 'run').join(', ')}.`,
      });
    }
  }

  return output;
}

function summarizeValidationFile(filename: string, raw: any) {
  const schema = String(raw.schema || 'unknown');
  const limitations: string[] = Array.isArray(raw.limitations)
    ? raw.limitations
    : Array.isArray(raw.not_qualified)
      ? raw.not_qualified
      : [];

  let status: 'qualified' | 'passed' | 'audit' | 'partial' = 'partial';
  if (schema.includes('audit')) status = 'audit';
  else if (raw.native_amd64_qemu_qualified || raw.phase_complete) status = 'qualified';
  else if (raw.ci?.passed && raw.ci?.passed === raw.ci?.triggered) status = 'passed';

  return {
    filename,
    schema,
    phase: raw.phase,
    date: raw.date,
    profile: raw.profile,
    status,
    ciPassed: raw.ci?.passed ?? raw.ci_workflows_passed,
    ciTriggered: raw.ci?.triggered,
    phaseComplete: raw.phase_complete,
    v1Complete: raw.v1_complete,
    nativeAmd64QemuQualified: raw.native_amd64_qemu_qualified,
    limitations,
  };
}

async function startServer() {
  const app = express();
  app.use(express.json());

  app.get('/api/overview', (_req, res) => {
    const workflows = walkFiles('.github/workflows').filter((f) => f.rel.endsWith('.yml') || f.rel.endsWith('.yaml'));
    const allDocs = walkFiles('docs').filter((f) => f.rel.endsWith('.md'));
    const driverDocs = walkFiles('docs/drivers').filter((f) => f.rel.endsWith('.md'));
    const terminalDocs = walkFiles('docs/terminal').filter((f) => f.rel.endsWith('.md'));
    const valDir = path.join(ROOT, 'docs/validation');
    const validationFiles = fs.existsSync(valDir)
      ? fs.readdirSync(valDir).filter((f) => f.endsWith('.json')).sort()
      : [];
    const q9Dir = path.join(ROOT, 'docs/evidence/q9');
    const q9Files = fs.existsSync(q9Dir)
      ? fs.readdirSync(q9Dir).filter((f) => f.endsWith('.json')).sort()
      : [];
    const exampleFiles = walkFiles('examples', 400);

    const arches = ['386', '68000', '68020', 'amd64', 'arm', 'arm64'].filter((a) =>
      fs.existsSync(path.join(ROOT, a))
    );

    const q9Data = loadQ9EvidenceFiles();
    const paired = q9Data.find((x) => x.filename === '49035769623-paired-and-pr.json');
    const q9QuickStats = (paired?.profiles || []).map((p: any) => ({
      profile: p.profile,
      trials: p.count,
      medianMs: p.medianMs,
      p95Ms: p.p95Ms,
      budgetMs: p.budgetMs,
      passedBudget: p.passedLatencyBudget,
    }));

    const w6 = readJsonSafe('docs/validation/compact-windows-w6-native.json');
    const clx02 = readJsonSafe('docs/validation/compact-linux-v1-phase2-acceptance.json');

    res.json({
      kernelIdentity: 'Ryzova Kernel 0.1.0-dev',
      upstreamBaseSha: 'a0806493926c04ce90d4e4a46961dec30a1054dd',
      licensePolicy: 'GPL-3.0-only (Ryzova code) / MIT (inherited 9front base)',
      statusSnapshot: 'December 4, 2026',
      counts: {
        workflows: workflows.length,
        docs: allDocs.length,
        driverDocs: driverDocs.length,
        terminalDocs: terminalDocs.length,
        validationRecords: validationFiles.length,
        q9EvidenceFiles: q9Files.length,
        exampleFiles: exampleFiles.length,
        architectures: arches,
      },
      milestones: [
        { id: 'H / U / T', status: 'Experimental', summary: 'Hardware, universal environment, and terminal foundations (T0–T8).', category: 'complete' },
        { id: 'C0–C10', status: 'Qualified (scoped)', summary: 'Compact architecture qualification within named profiles.', category: 'complete' },
        { id: 'S0–S12', status: 'Merged', summary: 'Integrated terminal, dev tools, services, and recovery (PR #189, 34/34 workflows).', category: 'complete' },
        { id: 'Q0–Q5', status: 'Merged', summary: 'Qualification roadmap, fresh terminal, jq/BusyBox/SQLite & build diagnostics (PR #194).', category: 'complete' },
        { id: 'Q6', status: 'In progress', summary: 'Service and resource qualification (Draft PR #195).', category: 'in_progress' },
        { id: 'Q7–Q12', status: 'Open', summary: 'Security, recovery, measurements, 24h soak, reproducibility, and RC replay.', category: 'planned' },
      ],
      claimBoundaries: [
        {
          area: 'Native kernel (AMD64)',
          demonstrated: 'Fresh 9front mk build, QEMU boot to native rc, #Z/version identity, 9P/ramfs & storage/network smoke tests.',
          notEstablished: 'Production stability, arbitrary physical hardware, stable ABI, public binary release.',
        },
        {
          area: 'Compact Linux',
          demonstrated: 'User-space AMD64 ELF interpreter, musl/BusyBox workloads, CLX-02 managed root & live mounts.',
          notEstablished: 'Full Linux V1 acceptance, arbitrary Linux binaries, general POSIX or desktop compatibility.',
        },
        {
          area: 'Compact Windows',
          demonstrated: 'Bounded AMD64 PE32+ interpreter, 18 W6 native QEMU fixtures, pinned jq 1.8.1 PE profile.',
          notEstablished: 'Complete Win32/Wine runtime, GUI/DirectX/.NET, physical-disk durability certification.',
        },
        {
          area: 'Compact macOS',
          demonstrated: 'Intel & ARM64 Mach-O interpretation on AMD64 QEMU guest; pinned jq 1.8.1 & in-memory SQLite 3.54.1.',
          notEstablished: 'macOS OS compatibility, native ARM64 Ryzova kernel boot, persistent SQLite/GUI workloads.',
        },
        {
          area: '9P & remote resources',
          demonstrated: 'Read-only 9P, explicit grants, guest TLS test paths, authenticated gateway/peer PoC.',
          notEstablished: 'Production end-to-end mTLS/PKI, remote physical RAM expansion, distributed process migration.',
        },
      ],
      q9QuickStats,
      validationSummary: {
        w6NativeQualified: Boolean(w6?.native_amd64_qemu_qualified),
        w6Cases: w6?.cases ? Object.keys(w6.cases).length : 0,
        clx02Complete: Boolean(clx02?.phase_complete),
        clx02CiPassed: Number(clx02?.ci?.passed || 0),
        linuxV1Complete: Boolean(clx02?.v1_complete),
        publicReleasePublished: false,
      },
    });
  });

  app.get('/api/q9', (_req, res) => {
    res.json({ files: loadQ9EvidenceFiles() });
  });

  app.get('/api/validations', (_req, res) => {
    const valDir = path.join(ROOT, 'docs/validation');
    if (!fs.existsSync(valDir)) return res.json({ records: [] });
    const files = fs.readdirSync(valDir).filter((f) => f.endsWith('.json')).sort();
    const records = files
      .map((filename) => {
        const raw = readJsonSafe(`docs/validation/${filename}`);
        return raw ? summarizeValidationFile(filename, raw) : null;
      })
      .filter(Boolean);
    res.json({ records });
  });

  app.get('/api/validations/:filename', (req, res) => {
    const filename = path.basename(req.params.filename);
    if (!filename.endsWith('.json')) return res.status(400).json({ error: 'Invalid filename' });
    const raw = readJsonSafe(`docs/validation/${filename}`);
    if (!raw) return res.status(404).json({ error: 'Validation record not found' });
    res.json({ filename, data: raw });
  });

  app.get('/api/foundations', (_req, res) => {
    res.json({
      phase0: readJsonSafe('ryzova-foundations/results_phase0.json'),
      phase1Grant: readJsonSafe('ryzova-foundations/results_phase1_grant.json'),
      phase1Jit: readJsonSafe('ryzova-foundations/results_phase1_jit.json'),
      phase2Abi: readJsonSafe('ryzova-foundations/results_phase2_abi.json'),
      phase3Cluster: readJsonSafe('ryzova-foundations/results_phase3_cluster.json'),
      phase4Q8: readJsonSafe('ryzova-foundations/results_phase4_q8.json'),
      phase4Q9: readJsonSafe('ryzova-foundations/results_phase4_q9.json'),
      phase5Repro: readJsonSafe('ryzova-foundations/results_phase5_repro.json'),
      phase5Rc: readJsonSafe('ryzova-foundations/results_phase5_rc.json'),
      w14: readJsonSafe('ryzova-foundations/results_w14.json'),
      w15: readJsonSafe('ryzova-foundations/results_w15.json'),
      w16: readJsonSafe('ryzova-foundations/results_w16.json'),
      w17: readJsonSafe('ryzova-foundations/results_w17.json'),
      w18: readJsonSafe('ryzova-foundations/results_w18.json'),
      w19: readJsonSafe('ryzova-foundations/results_w19.json'),
      m15: readJsonSafe('ryzova-foundations/results_m15.json'),
      m16: readJsonSafe('ryzova-foundations/results_m16.json'),
      m17: readJsonSafe('ryzova-foundations/results_m17.json'),
      m18: readJsonSafe('ryzova-foundations/results_m18.json'),
      k5: readJsonSafe('ryzova-foundations/results_k5.json'),
      k8: readJsonSafe('ryzova-foundations/results_k8.json'),
      abi: readJsonSafe('ryzova-foundations/results_abi.json'),
      mtls: readJsonSafe('ryzova-foundations/results_mtls.json'),
      hw: readJsonSafe('ryzova-foundations/results_hw.json'),
      files: walkFiles('ryzova-foundations', 120).map((f) => f.rel),
    });
  });

  app.get('/api/files', (req, res) => {
    const q = String(req.query.q || '').trim().toLowerCase();
    const groupFilter = String(req.query.group || 'all');

    const entries: any[] = [];
    for (const f of ALLOWED_TOP_FILES) {
      const full = path.join(ROOT, f);
      if (fs.existsSync(full)) {
        entries.push({
          path: f,
          name: f,
          group: 'root',
          size: fs.statSync(full).size,
          ext: path.extname(f),
        });
      }
    }

    for (const item of walkFiles('docs', 300)) {
      if (item.rel.startsWith('docs/evidence/')) continue;
      if (item.rel.startsWith('docs/validation/')) continue;
      let group = 'docs';
      if (item.rel.startsWith('docs/drivers/')) group = 'drivers';
      else if (item.rel.startsWith('docs/terminal/')) group = 'terminal';
      else if (item.rel.startsWith('docs/kernel-api/')) group = 'kernel-api';
      entries.push({
        path: item.rel,
        name: path.basename(item.rel),
        group,
        size: item.size,
        ext: path.extname(item.rel),
      });
    }

    for (const item of walkFiles('.github/workflows', 150)) {
      entries.push({
        path: item.rel,
        name: path.basename(item.rel),
        group: 'workflows',
        size: item.size,
        ext: path.extname(item.rel),
      });
    }

    for (const item of walkFiles('examples', 250)) {
      entries.push({
        path: item.rel,
        name: path.basename(item.rel),
        group: 'examples',
        size: item.size,
        ext: path.extname(item.rel),
      });
    }

    for (const item of walkFiles('ryzova-foundations', 120)) {
      entries.push({
        path: item.rel,
        name: path.basename(item.rel),
        group: 'examples',
        size: item.size,
        ext: path.extname(item.rel),
      });
    }

    const filtered = entries.filter((e) => {
      if (groupFilter !== 'all' && e.group !== groupFilter) return false;
      if (q && !e.path.toLowerCase().includes(q) && !e.name.toLowerCase().includes(q)) return false;
      return true;
    });

    res.json({ total: filtered.length, files: filtered });
  });

  app.get('/api/file', (req, res) => {
    const rel = String(req.query.path || '');
    const full = safeResolveRepoPath(rel);
    if (!full) return res.status(404).json({ error: 'File not found or not accessible' });
    const stat = fs.statSync(full);
    if (stat.size > 512 * 1024) {
      return res.status(413).json({ error: 'File exceeds 512 KB preview limit' });
    }
    const content = fs.readFileSync(full, 'utf8');
    res.json({
      path: rel.replace(/\\/g, '/'),
      size: stat.size,
      ext: path.extname(full),
      content,
    });
  });

  const isProd = process.env.NODE_ENV === 'production';
  if (!isProd) {
    const vite = await createViteServer({
      server: { middlewareMode: true, hmr: false },
      appType: 'spa',
    });
    app.use(vite.middlewares);
  } else {
    const distDir = path.join(ROOT, 'dist');
    app.use(express.static(distDir));
    app.use((_req, res) => {
      res.sendFile(path.join(distDir, 'index.html'));
    });
  }

  app.listen(PORT, '0.0.0.0', () => {
    console.log(`Ryzova Kernel Workbench listening on http://0.0.0.0:${PORT}`);
  });
}

startServer().catch((err) => {
  console.error('Failed to start server:', err);
  process.exit(1);
});
