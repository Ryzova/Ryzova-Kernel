import { useEffect, useState } from 'react';
import { CheckCircle2, Cpu, FileCode2, Lock, Layers, ShieldAlert } from 'lucide-react';

interface FoundationsData {
  phase0: {
    status: string;
    canonical_repo: string;
    manifest_file_count: number;
    baseline_manifest_sha256: string;
    remaining_url_drift: string[];
    remaining_spdx_agpl: string[];
    owner_actions_open: string[];
  } | null;
  phase1Grant: {
    status: string;
    tests_passed: number;
    formatted_sample: string;
    recursive_revocation: boolean;
    escalation_blocked: boolean;
  } | null;
  phase1Jit: {
    status: string;
    guest_instructions: number;
    scalar_ms: number;
    k5_batch_ms: number;
    k5_ir_cache_ms: number;
    k5_wx_jit_ms: number;
    jit_compile_ms: number;
    jit_code_bytes: number;
    speedup_batch: number;
    speedup_ir_cache: number;
    speedup_wx_jit: number;
    wx_enforced_rx_only: boolean;
    parity_all_4_tiers: boolean;
    checksum_rax: string;
  } | null;
  phase2Abi: {
    status: string;
    unit_tests: number;
    fuzz_iterations: number;
    fuzz_admitted: number;
    fuzz_rejected: number;
    asan_ubsan: string;
  } | null;
  phase3Cluster: {
    status: string;
    tests_run: number;
    tls_min_version: string;
    key_rotation_verified: boolean;
    per_user_acl_verified: boolean;
    replay_protection_verified: boolean;
    topology_note: string;
  } | null;
  phase4Q8: { status: string; tests_run: number } | null;
  phase4Q9: {
    status: string;
    reports: Record<string, { verdict: string; profiles: Record<string, { trials: number; p95_ms: number; max_cpu_s: number; within_budget: boolean }> }>;
  } | null;
  phase5Repro: {
    status: string;
    reproducible_bit_for_bit: boolean;
    objects_checked: number;
    build_a_sha256: Record<string, string>;
    matches: Record<string, boolean>;
  } | null;
  phase5Rc: {
    schema: string;
    workflows_inventoried: number;
    gates: Record<string, boolean>;
    passed_count: number;
    total_local_gates: number;
    open_blockers: string[];
    published: boolean;
    release_authorized: boolean;
    verdict: string;
  } | null;
  w14: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    max_virtual_image_gib: number;
    file_size_bytes: number;
    size_of_image_bytes: number;
    sections: number;
    subsystem: number;
    metadata_bytes_read: number;
    cert_signature_verified: boolean;
    import_modules: number;
    import_slots_total: number;
    import_matched: number;
    import_ordinals: number;
    delay_modules: number;
    delay_slots_total: number;
    delay_ordinals: number;
    delay_lazy_stubs_planned: number;
    code_exe_qualified: boolean;
  } | null;
  w15: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    virtual_span_gib: number;
    resident_ram_cap_kib: number;
    sparse_record_bytes: number;
    dense_pages_verified: number;
    dense_working_set_kib: number;
    peak_frames: number;
    sparse_packs: number;
    sparse_restores: number;
    swap_spills: number;
    swap_restores: number;
    compression_ratio: number;
    corruption_rejected: boolean;
    quota_enforced: boolean;
    physical_nvme_qualified: boolean;
  } | null;
  w16: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    teb_peb_offsets_verified: boolean;
    tls_slots: number;
    traversal_blocked: boolean;
    delay_load_lazy_bind_verified: boolean;
    wx_enforced_rx_only: boolean;
    trampoline_calls: number;
    trampoline_elapsed_ms: number;
    trampoline_ns_per_call: number;
    trampoline_checksum: string;
    real_v8_electron_qualified: boolean;
  } | null;
  w17: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    threads_verified: number;
    cs_counter_total: number;
    event_timeout_verified: boolean;
    handle_attenuation_verified: boolean;
    cross_pid_forgery_blocked: boolean;
    shm_ipc_bytes: number;
    renderer_child_exit: number;
    shm_checksum: string;
    electron_multi_proc_qualified: boolean;
  } | null;
  w18: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    resolution: string;
    full_frame_bytes: number;
    partial_damage_bytes: number;
    messages_dispatched: number;
    unicode_wm_char_verified: boolean;
    display_cap_enforced: boolean;
    queue_overflow_guarded: boolean;
    fb_checksum: string;
    gpu_hw_accel_qualified: boolean;
    win32_gui_apps_qualified: boolean;
  } | null;
  w19: {
    status: string;
    local_passed: number;
    local_total: number;
    repro_bit_for_bit: boolean;
    repro_objects_matched: number;
    repro_objects_total: number;
    staged_ladder: Record<string, string>;
    open_real_world_blockers: string[];
    code_exe_qualified: boolean;
    scale_100gb_production_qualified: boolean;
    verdict: string;
  } | null;
  m15: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    arch: string;
    page_size_bytes: number;
    virtual_span_bytes: number;
    metadata_bytes_read: number;
    dylib_total: number;
    dylib_strong: number;
    dylib_weak: number;
    dylib_reexport: number;
    objc_classes: number;
    mod_init_funcs: number;
    dag_cycle_rejected: boolean;
    signature_verified: boolean;
    fcp_app_qualified: boolean;
  } | null;
  m16: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    timeline_span_gib: number;
    slab_size_kib: number;
    ram_cap_kib: number;
    peak_slabs: number;
    seq_playback_hits: number;
    seq_prefetches: number;
    corruption_rejected: boolean;
    quota_enforced: boolean;
    physical_nvme_4k_qualified: boolean;
  } | null;
  m17: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    objc_msgsend_calls: number;
    objc_elapsed_ms: number;
    objc_ns_per_msg: number;
    objc_cache_hits: number;
    objc_cache_misses: number;
    arc_dealloc_verified: boolean;
    cf_dict_verified: boolean;
    gcd_serial_fifo_verified: boolean;
    gcd_concurrent_workers: number;
    gcd_barrier_sum: number;
    apple_objc_abi_qualified: boolean;
  } | null;
  m18: {
    status: string;
    tests_passed: number;
    tests_total: number;
    asan_ubsan: string;
    spsc_items_verified: number;
    spsc_drops: number;
    wx_enforced_rx_only: boolean;
    frames_scheduled: number;
    samples_per_frame: number;
    budget_60fps_ms: number;
    p50_ms: number;
    p95_ms: number;
    max_ms: number;
    dropped_frames: number;
    dsp_checksum: string;
    realtime_4k_hw_qualified: boolean;
  } | null;
  k5: {
    status: string;
    iterations: number;
    guest_instructions: number;
    scalar_ms: number;
    k5_batch_ms: number;
    k5_ir_cache_ms: number;
    speedup_batch: number;
    speedup_ir_cache: number;
    cache_hits: number;
    cache_misses: number;
    checksum_rax: string;
    parity_verified: boolean;
  } | null;
  k8: {
    status: string;
    record_bytes: number;
    offsets_tested: number;
    saved_per_million_bytes: number;
  } | null;
  abi: { status: string; tests_run: number } | null;
  mtls: { status: string; tests_run: number } | null;
  hw: {
    status: string;
    qemu_rejected: boolean;
    empty_gate_result: { qualified: boolean; errors: string[] };
  } | null;
  files: string[];
}

interface Props {
  onOpenFile: (path: string) => void;
}

export default function FoundationsView({ onOpenFile }: Props) {
  const [data, setData] = useState<FoundationsData | null>(null);

  useEffect(() => {
    fetch('/api/foundations')
      .then((r) => r.json())
      .then((d: FoundationsData) => setData(d))
      .catch(() => {});
  }, []);

  if (!data) {
    return <div className="p-6 font-mono text-xs text-[#8092a8]">Loading verified foundations results…</div>;
  }

  const maxMs = Math.max(data.k5?.scalar_ms || 1, data.k5?.k5_batch_ms || 1, data.k5?.k5_ir_cache_ms || 1);

  return (
    <div className="space-y-4">
      <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14] font-mono text-xs text-[#9cb0c5]">
        <div className="text-[#f0f6fc] font-semibold mb-1">
          Drop-in reference implementations built &amp; verified in this container (gcc -O2 -std=c11 + Python 3 + OpenSSL 3)
        </div>
        <div className="text-[#788ca3]">
          Note: full repo directories <code className="text-cyan-300">sys/</code>, <code className="text-cyan-300">ryzova/</code>, and{' '}
          <code className="text-cyan-300">scripts/</code> are absent from this import snapshot, so these standalone GPL-3.0-only modules
          are ready to copy into the full Ryzova-Kernel checkout. Physical hardware qualification remains fail-closed.
        </div>
      </div>

      {data.phase0 && (
        <div className="p-4 rounded border border-emerald-500/30 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <CheckCircle2 className="w-4 h-4 text-emerald-400" />
              Phase 0 — Baseline, Hygiene &amp; Trust Lock
            </span>
            <span className="text-emerald-300">{data.phase0.status} (fail-closed check)</span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>repo: {data.phase0.canonical_repo}</span>
            <span>url drift: {data.phase0.remaining_url_drift.length}</span>
            <span>agpl headers: {data.phase0.remaining_spdx_agpl.length}</span>
            <span>manifest files: {data.phase0.manifest_file_count}</span>
          </div>
          <div className="text-[11px] text-[#73869e] break-all">
            baseline sha256: <code className="text-cyan-300">{data.phase0.baseline_manifest_sha256}</code>
          </div>
          <div className="text-[11px] text-amber-300/90 pt-1">
            Open owner actions: {data.phase0.owner_actions_open.length} (enable GitHub private vulnerability reporting, add private security email, full checkout #Z build, third-party asset review).
          </div>
        </div>
      )}

      {(data.phase1Grant || data.phase1Jit) && (
        <div className="grid grid-cols-1 lg:grid-cols-2 gap-4">
          {data.phase1Jit && (
            <div className="p-4 rounded border border-cyan-500/35 bg-[#0b0f14] font-mono text-xs space-y-2.5">
              <div className="flex items-center justify-between gap-2">
                <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                  <Cpu className="w-4 h-4 text-cyan-400" />
                  Phase 1 — K5 4-Tier + W^X Micro-JIT
                </span>
                <span className="text-emerald-300">{data.phase1Jit.status}</span>
              </div>
              <div className="space-y-1.5 text-[11px]">
                {[
                  { label: 'Scalar', ms: data.phase1Jit.scalar_ms, mult: '1.00×', cls: 'bg-slate-500/70' },
                  { label: 'K5 Batch', ms: data.phase1Jit.k5_batch_ms, mult: `${data.phase1Jit.speedup_batch}×`, cls: 'bg-cyan-500/70' },
                  { label: 'K5 IR Cache', ms: data.phase1Jit.k5_ir_cache_ms, mult: `${data.phase1Jit.speedup_ir_cache}×`, cls: 'bg-sky-400/80' },
                  { label: 'K5 W^X JIT', ms: data.phase1Jit.k5_wx_jit_ms, mult: `${data.phase1Jit.speedup_wx_jit}×`, cls: 'bg-emerald-400' },
                ].map((row) => (
                  <div key={row.label}>
                    <div className="flex justify-between text-[#c9d4e0] mb-0.5">
                      <span>{row.label}</span>
                      <span>
                        {row.ms.toFixed(3)} ms ({row.mult})
                      </span>
                    </div>
                    <div className="h-1.5 bg-[#161e29] rounded overflow-hidden">
                      <div
                        className={`h-full ${row.cls}`}
                        style={{ width: `${Math.max(1.5, (row.ms / Math.max(data.phase1Jit!.scalar_ms, 1)) * 100)}%` }}
                      />
                    </div>
                  </div>
                ))}
              </div>
              <div className="text-[11px] text-[#7e91a8] flex flex-wrap gap-x-3 gap-y-1 pt-1">
                <span>W^X r-xp: {String(data.phase1Jit.wx_enforced_rx_only)}</span>
                <span>stub: {data.phase1Jit.jit_code_bytes} B ({data.phase1Jit.jit_compile_ms} ms)</span>
                <span>parity: {String(data.phase1Jit.parity_all_4_tiers)}</span>
              </div>
            </div>
          )}

          {data.phase1Grant && (
            <div className="p-4 rounded border border-cyan-500/35 bg-[#0b0f14] font-mono text-xs space-y-2">
              <div className="flex items-center justify-between gap-2">
                <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                  <Lock className="w-4 h-4 text-cyan-400" />
                  Phase 1 — #Z/grant Kernel Capabilities
                </span>
                <span className="text-emerald-300">
                  {data.phase1Grant.status} ({data.phase1Grant.tests_passed} tests)
                </span>
              </div>
              <p className="text-[11px] text-[#8396ad] leading-relaxed">
                Default-deny monotonic attenuation (<code className="text-cyan-300">fs_read</code>,{' '}
                <code className="text-cyan-300">fs_write</code>, <code className="text-cyan-300">net_out</code>,{' '}
                <code className="text-cyan-300">display</code>, <code className="text-cyan-300">exec_compact</code>,{' '}
                <code className="text-cyan-300">cluster</code>). Escalation blocked and parent revocation cascades to all descendants.
              </p>
              <div className="text-[11px] text-[#9cb0c5] bg-[#070a0e] border border-[#1d2530] rounded px-2.5 py-1.5">
                {data.phase1Grant.formatted_sample}
              </div>
            </div>
          )}
        </div>
      )}

      {data.phase2Abi && (
        <div className="p-4 rounded border border-emerald-500/30 bg-[#0b0f14] font-mono text-xs flex flex-wrap items-center justify-between gap-2">
          <div>
            <div className="text-[#f0f6fc] font-semibold">
              Phase 2 — Native C11 ABI Loader + Header Fuzzer + Q1 Console DX
            </div>
            <div className="text-[11px] text-[#8396ad] mt-1">
              {data.phase2Abi.unit_tests}/8 unit checks · {data.phase2Abi.fuzz_iterations.toLocaleString()} fuzzed ELF/PE/Mach-O headers
              ({data.phase2Abi.fuzz_rejected.toLocaleString()} rejected, {data.phase2Abi.fuzz_admitted} false admits) · ASan/UBSan:{' '}
              <strong className="text-emerald-300">{data.phase2Abi.asan_ubsan}</strong>
            </div>
          </div>
          <span className="text-emerald-300">{data.phase2Abi.status}</span>
        </div>
      )}

      {data.phase3Cluster && (
        <div className="p-4 rounded border border-emerald-500/30 bg-[#0b0f14] font-mono text-xs flex flex-wrap items-center justify-between gap-2">
          <div>
            <div className="text-[#f0f6fc] font-semibold">
              Phase 3 — Option B /cluster/ {data.phase3Cluster.tls_min_version} mTLS + Per-User 9P ACL Gateway
            </div>
            <div className="text-[11px] text-[#8396ad] mt-1">
              {data.phase3Cluster.tests_run}/4 tests · key rotation: {String(data.phase3Cluster.key_rotation_verified)} · per-user ACL:{' '}
              {String(data.phase3Cluster.per_user_acl_verified)} · replay guard: {String(data.phase3Cluster.replay_protection_verified)}
            </div>
            <div className="text-[10px] text-amber-300/85 mt-1">{data.phase3Cluster.topology_note}</div>
          </div>
          <span className="text-emerald-300">{data.phase3Cluster.status}</span>
        </div>
      )}

      {(data.phase4Q8 || data.phase4Q9) && (
        <div className="grid grid-cols-1 lg:grid-cols-2 gap-4">
          {data.phase4Q8 && (
            <div className="p-4 rounded border border-emerald-500/30 bg-[#0b0f14] font-mono text-xs space-y-1.5">
              <div className="flex items-center justify-between">
                <span className="text-[#f0f6fc] font-semibold">Phase 4 — Q8 Signed Recovery Harness</span>
                <span className="text-emerald-300">
                  {data.phase4Q8.status} ({data.phase4Q8.tests_run}/4)
                </span>
              </div>
              <p className="text-[11px] text-[#8396ad]">
                Verified crash-before-commit preserves durable generation, retry restores kernel + dispatcher + user canary,
                rollback/tamper/bad-signer rejected.
              </p>
            </div>
          )}

          {data.phase4Q9 && (
            <div className="p-4 rounded border border-amber-500/40 bg-[#0b0f14] font-mono text-xs space-y-1.5">
              <div className="flex items-center justify-between">
                <span className="text-[#f0f6fc] font-semibold">Phase 4 — Q9 Budget Gate (Real Evidence)</span>
                <span className="text-amber-300">OVER BUDGET ({data.phase4Q9.status})</span>
              </div>
              <p className="text-[11px] text-[#9cb0c5]">
                Fail-closed gate caught real QEMU TCG misses vs 5,000 ms p95 budget:
                {Object.entries(data.phase4Q9.reports['49035769623-paired-and-pr.json']?.profiles || {})
                  .map(([k, v]) => ` ${k}=${Math.round(v.p95_ms)}ms`)
                  .join(' ·')}
              </p>
            </div>
          )}
        </div>
      )}

      {(data.phase5Repro || data.phase5Rc) && (
        <div className="grid grid-cols-1 lg:grid-cols-2 gap-4">
          {data.phase5Repro && (
            <div className="p-4 rounded border border-emerald-500/30 bg-[#0b0f14] font-mono text-xs space-y-2">
              <div className="flex items-center justify-between gap-2">
                <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                  <CheckCircle2 className="w-4 h-4 text-emerald-400" />
                  Phase 5 — Q11 Double-Build Reproducibility
                </span>
                <span className="text-emerald-300">
                  {data.phase5Repro.status} ({data.phase5Repro.objects_checked}/{data.phase5Repro.objects_checked})
                </span>
              </div>
              <div className="text-[11px] text-[#8396ad]">
                bit-for-bit identical: <strong className="text-emerald-300">{String(data.phase5Repro.reproducible_bit_for_bit)}</strong>
              </div>
              <div className="space-y-1 text-[10px] text-[#9cb0c5]">
                {Object.entries(data.phase5Repro.build_a_sha256).map(([obj, hash]) => (
                  <div key={obj} className="flex items-center justify-between gap-2 bg-[#070a0e] border border-[#1d2530] rounded px-2 py-1">
                    <span className="text-cyan-300">{obj}</span>
                    <span className="truncate max-w-[200px] text-[#73869e]" title={hash}>{hash}</span>
                    <span className={data.phase5Repro?.matches[obj] ? 'text-emerald-300' : 'text-rose-300'}>
                      {data.phase5Repro?.matches[obj] ? 'match' : 'drift'}
                    </span>
                  </div>
                ))}
              </div>
            </div>
          )}

          {data.phase5Rc && (
            <div className="p-4 rounded border border-amber-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
              <div className="flex items-center justify-between gap-2">
                <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                  <ShieldAlert className="w-4 h-4 text-amber-400" />
                  Phase 5 — Q12 RC Readiness Gate
                </span>
                <span className="text-amber-300">
                  {data.phase5Rc.passed_count}/{data.phase5Rc.total_local_gates} local gates
                </span>
              </div>
              <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-3 gap-y-1">
                <span>verdict: <strong className="text-amber-300">{data.phase5Rc.verdict}</strong></span>
                <span>published: {String(data.phase5Rc.published)}</span>
                <span>workflows: {data.phase5Rc.workflows_inventoried}</span>
              </div>
              <div className="text-[10px] text-[#7e91a8]">
                Open blockers ({data.phase5Rc.open_blockers.length}):{' '}
                <span className="text-amber-200/90">{data.phase5Rc.open_blockers.join(', ')}</span>
              </div>
            </div>
          )}
        </div>
      )}

      {data.w14 && (
        <div className="p-4 rounded border border-cyan-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Layers className="w-4 h-4 text-cyan-400" />
              Compact Windows W14 — 64-bit Streaming PE32+ &amp; Delay-Load Admission
            </span>
            <span className="text-emerald-300">
              {data.w14.status} ({data.w14.tests_passed}/{data.w14.tests_total} · ASan/UBSan {data.w14.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>ceiling: {data.w14.max_virtual_image_gib} GiB</span>
            <span>fixture: {(data.w14.file_size_bytes / 1e6).toFixed(1)} MB disk / {(data.w14.size_of_image_bytes / 1e6).toFixed(1)} MB virt</span>
            <span>streamed read: <strong className="text-cyan-300">{(data.w14.metadata_bytes_read / 1024).toFixed(1)} KiB</strong></span>
            <span>sections: {data.w14.sections} · subsystem: {data.w14.subsystem} (GUI gated)</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>normal imports: {data.w14.import_slots_total} across {data.w14.import_modules} mods ({data.w14.import_matched} matched, {data.w14.import_ordinals} ord)</span>
            <span>delay-load: {data.w14.delay_slots_total} across {data.w14.delay_modules} mods ({data.w14.delay_lazy_stubs_planned} lazy stubs)</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Cert metadata parsed only (signature verified: {String(data.w14.cert_signature_verified)}) · Real Code.exe qualified: {String(data.w14.code_exe_qualified)}
          </div>
        </div>
      )}

      {data.w15 && (
        <div className="p-4 rounded border border-cyan-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Cpu className="w-4 h-4 text-cyan-400" />
              Compact Windows W15 — 100 GiB Demand Pager &amp; Compressed Swap
            </span>
            <span className="text-emerald-300">
              {data.w15.status} ({data.w15.tests_passed}/{data.w15.tests_total} · ASan/UBSan {data.w15.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>span: <strong className="text-cyan-300">{data.w15.virtual_span_gib} GiB</strong></span>
            <span>RAM cap: {data.w15.resident_ram_cap_kib} KiB (peak {data.w15.peak_frames} frames)</span>
            <span>dense dirty verified: {data.w15.dense_pages_verified} pages ({data.w15.dense_working_set_kib} KiB, 8× oversub)</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>K8 sparse: {data.w15.sparse_record_bytes} B ({data.w15.sparse_packs} packed / {data.w15.sparse_restores} restored)</span>
            <span>swap: {data.w15.swap_spills} spills / {data.w15.swap_restores} restores ({data.w15.compression_ratio}× RLE)</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Corruption rejected: {String(data.w15.corruption_rejected)} · Quota enforced: {String(data.w15.quota_enforced)} · Physical NVMe qualified: {String(data.w15.physical_nvme_qualified)}
          </div>
        </div>
      )}

      {data.w16 && (
        <div className="p-4 rounded border border-cyan-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Lock className="w-4 h-4 text-cyan-400" />
              Compact Windows W16 — Win64 ABI, Dynamic Loader &amp; W^X Trampoline
            </span>
            <span className="text-emerald-300">
              {data.w16.status} ({data.w16.tests_passed}/{data.w16.tests_total} · ASan/UBSan {data.w16.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>W^X r-xp: <strong className="text-emerald-300">{String(data.w16.wx_enforced_rx_only)}</strong></span>
            <span>trampoline: {data.w16.trampoline_calls.toLocaleString()} calls in {data.w16.trampoline_elapsed_ms} ms (<strong className="text-cyan-300">{data.w16.trampoline_ns_per_call} ns/call</strong>)</span>
            <span>TLS slots: {data.w16.tls_slots}</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>TEB/PEB offsets: {String(data.w16.teb_peb_offsets_verified)}</span>
            <span>traversal blocked: {String(data.w16.traversal_blocked)}</span>
            <span>delay-load bind: {String(data.w16.delay_load_lazy_bind_verified)}</span>
            <span>checksum: {data.w16.trampoline_checksum}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Real V8/Electron qualified: {String(data.w16.real_v8_electron_qualified)} (still requires W17 IPC + W18 GUI compositor)
          </div>
        </div>
      )}

      {data.w17 && (
        <div className="p-4 rounded border border-cyan-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Layers className="w-4 h-4 text-cyan-400" />
              Compact Windows W17 — Multi-Process IPC, Shared Memory &amp; Thread Sync
            </span>
            <span className="text-emerald-300">
              {data.w17.status} ({data.w17.tests_passed}/{data.w17.tests_total} · ASan/UBSan {data.w17.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>threads: {data.w17.threads_verified} (counter={data.w17.cs_counter_total.toLocaleString()})</span>
            <span>forked renderer SHM: {(data.w17.shm_ipc_bytes / 1024).toFixed(0)} KiB (exit {data.w17.renderer_child_exit})</span>
            <span>checksum: {data.w17.shm_checksum}</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>event timeout: {String(data.w17.event_timeout_verified)}</span>
            <span>handle attenuation: {String(data.w17.handle_attenuation_verified)}</span>
            <span>cross-PID forgery blocked: {String(data.w17.cross_pid_forgery_blocked)}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Electron multi-proc qualified: {String(data.w17.electron_multi_proc_qualified)} (still requires W18 GUI compositor)
          </div>
        </div>
      )}

      {data.w18 && (
        <div className="p-4 rounded border border-cyan-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <CheckCircle2 className="w-4 h-4 text-cyan-400" />
              Compact Windows W18 — Win32 Message Loop &amp; Software Compositor
            </span>
            <span className="text-emerald-300">
              {data.w18.status} ({data.w18.tests_passed}/{data.w18.tests_total} · ASan/UBSan {data.w18.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>surface: {data.w18.resolution} ({(data.w18.full_frame_bytes / 1e6).toFixed(2)} MB BGRA32)</span>
            <span>damage blit: <strong className="text-cyan-300">{data.w18.partial_damage_bytes} B</strong></span>
            <span>messages: {data.w18.messages_dispatched} (Unicode WM_CHAR: {String(data.w18.unicode_wm_char_verified)})</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>display cap enforced: {String(data.w18.display_cap_enforced)}</span>
            <span>queue guard: {String(data.w18.queue_overflow_guarded)}</span>
            <span>fb checksum: {data.w18.fb_checksum}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            GPU HW accel: {String(data.w18.gpu_hw_accel_qualified)} · Real Win32 GUI apps qualified: {String(data.w18.win32_gui_apps_qualified)}
          </div>
        </div>
      )}

      {data.w19 && (
        <div className="p-4 rounded border border-amber-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <ShieldAlert className="w-4 h-4 text-amber-400" />
              Compact Windows W19 — Staged App Ladder &amp; Qualification Gate
            </span>
            <span className="text-emerald-300">
              {data.w19.local_passed}/{data.w19.local_total} foundations · {data.w19.repro_objects_matched}/{data.w19.repro_objects_total} bit-repro
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>verdict: <strong className="text-amber-300">{data.w19.verdict}</strong></span>
            <span>repro bit-for-bit: {String(data.w19.repro_bit_for_bit)}</span>
          </div>
          <div className="grid grid-cols-1 md:grid-cols-2 gap-1.5 text-[10px]">
            {Object.entries(data.w19.staged_ladder).map(([k, v]) => (
              <div key={k} className="bg-[#070a0e] border border-[#1d2530] rounded px-2 py-1 flex justify-between gap-2">
                <span className="text-cyan-300">{k}</span>
                <span className="text-amber-200/90 text-right">{v}</span>
              </div>
            ))}
          </div>
          <div className="text-[10px] text-[#7e91a8]">
            Open real-world blockers ({data.w19.open_real_world_blockers.length}):{' '}
            <span className="text-amber-200/90">{data.w19.open_real_world_blockers.join(', ')}</span>
          </div>
        </div>
      )}

      {data.m15 && (
        <div className="p-4 rounded border border-indigo-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Layers className="w-4 h-4 text-indigo-400" />
              Compact macOS M15 — Streaming Mach-O64 &amp; dyld DAG (FCP-Shaped)
            </span>
            <span className="text-emerald-300">
              {data.m15.status} ({data.m15.tests_passed}/{data.m15.tests_total} · ASan/UBSan {data.m15.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>arch: {data.m15.arch} ({data.m15.page_size_bytes / 1024} KiB pages)</span>
            <span>span: {(data.m15.virtual_span_bytes / (1024 * 1024)).toFixed(0)} MiB</span>
            <span>streamed read: <strong className="text-indigo-300">{data.m15.metadata_bytes_read} B</strong></span>
            <span>dylibs: {data.m15.dylib_total} ({data.m15.dylib_strong} strong, {data.m15.dylib_weak} weak, {data.m15.dylib_reexport} re-export)</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>ObjC classes: {data.m15.objc_classes}</span>
            <span>mod_init ctors: {data.m15.mod_init_funcs}</span>
            <span>DAG cycle rejected: {String(data.m15.dag_cycle_rejected)}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Signature verified: {String(data.m15.signature_verified)} (envelope only) · Real Final Cut Pro qualified: {String(data.m15.fcp_app_qualified)}
          </div>
        </div>
      )}

      {data.m16 && (
        <div className="p-4 rounded border border-indigo-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Cpu className="w-4 h-4 text-indigo-400" />
              Compact macOS M16 — 120 GiB Media Timeline Cache &amp; Prefetch
            </span>
            <span className="text-emerald-300">
              {data.m16.status} ({data.m16.tests_passed}/{data.m16.tests_total} · ASan/UBSan {data.m16.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>timeline: <strong className="text-indigo-300">{data.m16.timeline_span_gib} GiB</strong></span>
            <span>RAM cap: {data.m16.ram_cap_kib} KiB (peak {data.m16.peak_slabs} × {data.m16.slab_size_kib} KiB slabs)</span>
            <span>sequential playback hits: <strong className="text-emerald-300">{data.m16.seq_playback_hits}/64</strong> ({data.m16.seq_prefetches} prefetches)</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Corruption rejected: {String(data.m16.corruption_rejected)} · Quota enforced: {String(data.m16.quota_enforced)} · Physical NVMe 4K qualified: {String(data.m16.physical_nvme_4k_qualified)}
          </div>
        </div>
      )}

      {data.m17 && (
        <div className="p-4 rounded border border-indigo-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Layers className="w-4 h-4 text-indigo-400" />
              Compact macOS M17 — ObjC Inline Cache, ARC, CF &amp; Multi-Queue GCD
            </span>
            <span className="text-emerald-300">
              {data.m17.status} ({data.m17.tests_passed}/{data.m17.tests_total} · ASan/UBSan {data.m17.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>objc_msgSend: {data.m17.objc_msgsend_calls.toLocaleString()} calls in {data.m17.objc_elapsed_ms} ms (<strong className="text-indigo-300">{data.m17.objc_ns_per_msg} ns/msg</strong>)</span>
            <span>cache: {data.m17.objc_cache_hits.toLocaleString()} hits / {data.m17.objc_cache_misses} miss</span>
          </div>
          <div className="text-[11px] text-[#8396ad] flex flex-wrap gap-x-4 gap-y-1">
            <span>ARC dealloc: {String(data.m17.arc_dealloc_verified)}</span>
            <span>CFDict: {String(data.m17.cf_dict_verified)}</span>
            <span>GCD serial FIFO: {String(data.m17.gcd_serial_fifo_verified)}</span>
            <span>GCD {data.m17.gcd_concurrent_workers}-worker barrier sum: {data.m17.gcd_barrier_sum}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            Apple objc4/Swift ABI qualified: {String(data.m17.apple_objc_abi_qualified)}
          </div>
        </div>
      )}

      {data.m18 && (
        <div className="p-4 rounded border border-indigo-500/40 bg-[#0b0f14] font-mono text-xs space-y-2">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Cpu className="w-4 h-4 text-indigo-400" />
              Compact macOS M18 — Lock-Free SPSC Ring &amp; W^X 60 fps DSP Scheduler
            </span>
            <span className="text-emerald-300">
              {data.m18.status} ({data.m18.tests_passed}/{data.m18.tests_total} · ASan/UBSan {data.m18.asan_ubsan})
            </span>
          </div>
          <div className="text-[11px] text-[#9cb0c5] flex flex-wrap gap-x-4 gap-y-1">
            <span>SPSC: {data.m18.spsc_items_verified.toLocaleString()} items ({data.m18.spsc_drops} drops)</span>
            <span>W^X r-xp: <strong className="text-emerald-300">{String(data.m18.wx_enforced_rx_only)}</strong></span>
            <span>p50={data.m18.p50_ms}ms · p95=<strong className="text-indigo-300">{data.m18.p95_ms}ms</strong> · max={data.m18.max_ms}ms / {data.m18.budget_60fps_ms}ms</span>
            <span>drops: {data.m18.dropped_frames}</span>
          </div>
          <div className="text-[10px] text-amber-300/90">
            checksum: {data.m18.dsp_checksum} · Real 4K60 HW qualified: {String(data.m18.realtime_4k_hw_qualified)}
          </div>
        </div>
      )}

      <div className="grid grid-cols-1 lg:grid-cols-2 gap-4">
        <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14] space-y-3">
          <div className="flex items-center justify-between font-mono text-xs">
            <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
              <Cpu className="w-4 h-4 text-cyan-400" />
              1. K5 Engine + IR Cache (3M guest insns)
            </span>
            <span className="inline-flex items-center gap-1 text-emerald-300">
              <CheckCircle2 className="w-3.5 h-3.5" /> {data.k5?.status}
            </span>
          </div>

          {data.k5 && (
            <div className="space-y-2 font-mono text-xs">
              {[
                { label: 'Scalar', ms: data.k5.scalar_ms, note: '1.00×', color: 'bg-slate-500/70' },
                { label: 'K5 Batch', ms: data.k5.k5_batch_ms, note: `${data.k5.speedup_batch}×`, color: 'bg-cyan-500/70' },
                { label: 'K5 IR Cache', ms: data.k5.k5_ir_cache_ms, note: `${data.k5.speedup_ir_cache}×`, color: 'bg-emerald-500/70' },
              ].map((row) => (
                <div key={row.label}>
                  <div className="flex justify-between text-[#c9d4e0] mb-1">
                    <span>{row.label}</span>
                    <span>
                      {row.ms.toFixed(3)} ms ({row.note})
                    </span>
                  </div>
                  <div className="h-2 bg-[#161e29] rounded overflow-hidden">
                    <div className={`h-full ${row.color}`} style={{ width: `${(row.ms / maxMs) * 100}%` }} />
                  </div>
                </div>
              ))}
              <div className="pt-2 text-[11px] text-[#73869e] flex flex-wrap gap-x-4 gap-y-1">
                <span>hits: {data.k5.cache_hits.toLocaleString()}</span>
                <span>misses: {data.k5.cache_misses}</span>
                <span>rax: {data.k5.checksum_rax}</span>
              </div>
            </div>
          )}

          {data.k8 && (
            <div className="pt-3 border-t border-[#1b232e] font-mono text-[11px] text-[#9cb0c5]">
              K8 Sparse Pager: <strong className="text-emerald-300">{data.k8.record_bytes} B/record</strong> ·{' '}
              {data.k8.offsets_tested} offsets verified · {(data.k8.saved_per_million_bytes / 1e6).toFixed(1)} MB saved / 1M records
            </div>
          )}
        </div>

        <div className="space-y-4">
          <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14] font-mono text-xs">
            <div className="flex items-center justify-between mb-2">
              <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                <Layers className="w-4 h-4 text-cyan-400" />
                2. Compact V1 ABI &amp; Capability Gate
              </span>
              <span className="text-emerald-300">{data.abi?.status} ({data.abi?.tests_run} tests)</span>
            </div>
            <p className="text-[11px] text-[#8396ad] leading-relaxed">
              Fail-closed admission for AMD64 Linux ELF64 (musl + W11 X11), Windows PE32+ (Win32/GDI32), and macOS Mach-O64 (Cocoa/AppKit).
              Rejects wrong CPU, missing imports, Winsock, and ungranted display access.
            </p>
          </div>

          <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14] font-mono text-xs">
            <div className="flex items-center justify-between mb-2">
              <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                <Lock className="w-4 h-4 text-cyan-400" />
                3. Option B mTLS /cluster/ Control Plane
              </span>
              <span className="text-emerald-300">{data.mtls?.status} ({data.mtls?.tests_run} tests)</span>
            </div>
            <p className="text-[11px] text-[#8396ad] leading-relaxed">
              Derives peer identity directly from the live TLS socket certificate SHA-256 (ephemeral ECDSA certs via OpenSSL 3).
              Verified lease revocation, stale-generation rejection, expiry, untrusted-cert refusal, and local fallback.
            </p>
          </div>

          <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14] font-mono text-xs">
            <div className="flex items-center justify-between mb-2">
              <span className="flex items-center gap-2 text-[#f0f6fc] font-semibold">
                <ShieldAlert className="w-4 h-4 text-amber-400" />
                Physical Hardware Evidence Gate
              </span>
              <span className="text-amber-300">fail-closed ({data.hw?.status})</span>
            </div>
            <p className="text-[11px] text-[#8396ad] leading-relaxed">
              Empty <code className="text-cyan-300">physical-tests.json</code> stays unqualified ({String(data.hw?.empty_gate_result.qualified)}).
              Synthetic QEMU entries are explicitly rejected ({String(data.hw?.qemu_rejected)}).
            </p>
          </div>
        </div>
      </div>

      <div className="p-4 rounded border border-[#1d2530] bg-[#0b0f14]">
        <div className="font-mono text-[11px] uppercase tracking-wider text-[#6e8199] mb-2">
          Source &amp; result files under ryzova-foundations/
        </div>
        <div className="flex flex-wrap gap-2">
          {data.files
            .filter((f) => !f.endsWith('.json'))
            .map((file) => (
              <button
                key={file}
                type="button"
                onClick={() => onOpenFile(file)}
                className="inline-flex items-center gap-1.5 px-2.5 py-1 rounded bg-[#121922] border border-[#222d3c] font-mono text-[11px] text-cyan-200 hover:border-cyan-500/50 cursor-pointer"
              >
                <FileCode2 className="w-3 h-3" />
                {file}
              </button>
            ))}
        </div>
      </div>
    </div>
  );
}
