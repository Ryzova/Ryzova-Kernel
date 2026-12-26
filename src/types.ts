export interface OverviewData {
  kernelIdentity: string;
  upstreamBaseSha: string;
  licensePolicy: string;
  statusSnapshot: string;
  counts: {
    workflows: number;
    docs: number;
    driverDocs: number;
    terminalDocs: number;
    validationRecords: number;
    q9EvidenceFiles: number;
    exampleFiles: number;
    architectures: string[];
  };
  milestones: {
    id: string;
    status: string;
    summary: string;
    category: 'complete' | 'in_progress' | 'planned';
  }[];
  claimBoundaries: {
    area: string;
    demonstrated: string;
    notEstablished: string;
  }[];
  q9QuickStats: {
    profile: string;
    trials: number;
    medianMs: number;
    p95Ms: number;
    budgetMs: number;
    passedBudget: boolean;
  }[];
  validationSummary: {
    w6NativeQualified: boolean;
    w6Cases: number;
    clx02Complete: boolean;
    clx02CiPassed: number;
    linuxV1Complete: boolean;
    publicReleasePublished: boolean;
  };
}

export interface FileEntry {
  path: string;
  name: string;
  group: 'root' | 'docs' | 'drivers' | 'terminal' | 'kernel-api' | 'workflows' | 'examples';
  size: number;
  ext: string;
}

export interface Q9ProfileStats {
  profile: string;
  count: number;
  passedCount: number;
  minMs: number;
  medianMs: number;
  p95Ms: number;
  maxMs: number;
  medianCpuS: number;
  maxCpuS: number;
  totalWriteBytes: number;
  rssDeltaBytes: number;
  budgetMs: number;
  cpuBudgetS: number;
  passedLatencyBudget: boolean;
  passedCpuBudget: boolean;
  samplesMs: number[];
  samplesCpuS: number[];
}

export interface Q9BootTrial {
  trial: number;
  elapsedMs: number;
  passed: boolean;
  qemu: string;
  hostKernel: string;
  hostCpus: number;
  vmRssBytes: number;
  loadavg: number[];
}

export interface Q9EvidenceFile {
  filename: string;
  title: string;
  runId?: number | string;
  jobId?: number | string;
  sourceRevision?: string;
  verdict: string;
  limitP95Ms: number;
  runsCount: number;
  totalTrials: number;
  profiles: Q9ProfileStats[];
  boots: Q9BootTrial[];
  notes?: string;
}

export interface ValidationRecordSummary {
  filename: string;
  schema: string;
  phase?: string;
  date?: string;
  profile?: string;
  status: 'qualified' | 'passed' | 'audit' | 'partial';
  ciPassed?: number;
  ciTriggered?: number;
  phaseComplete?: boolean;
  v1Complete?: boolean;
  nativeAmd64QemuQualified?: boolean;
  limitations: string[];
}

export interface W6Case {
  name: string;
  status: number;
  executed: number;
  exited?: number;
  code?: number;
  steps?: number;
  stop?: string;
  ip?: number;
  owned?: number;
  guest?: number;
  open?: number;
  peak_handles?: number;
  heap?: number;
  error?: number;
  admission?: number;
  calls?: Record<string, number>;
  sha256?: string;
}
