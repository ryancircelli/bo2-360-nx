#!/usr/bin/env python3
"""abverdict: sequential A/B speed verdict from runq perf runs.
usage: abverdict.py --a OUT [OUT..] --b OUT [OUT..] [--sigma 0.01] [--min-effect 0.01] [--max-pairs 3] [--skip 60]
Each OUT is a runq --out dir (reads OUT/run/perf.tsv). Runs whose 60 s bins collapse
(min bin < 60% of run median) or that runq marked invalid in result.json (contention, throttling, game stopped) must be rerun.
Verdict after each pair: FASTER/SLOWER when |delta| > z*se, SAME when the 95% CI sits
inside +-min-effect, else MORE (run another pair, up to --max-pairs).
--bench: deterministic bench runs (runq class bench, SDK bench_frames + clock_frame_lock_hz; may run concurrently and
beside builds). Compares result.json bench.work_m_per_frame (CPU instructions minus spin per frame, lower = faster) and
bench.gpu_ms_per_frame, each with Welch statistics over the N runs per side (>= 2 each; noise comes from the runs)."""
import argparse,json,os,statistics as st,math,sys
SIGMA={'town4':0.004,'splitscreen4':0.0075,'splitscreen4-long':0.01}  # same-build run-to-run CV measured 11-10..11-15
def route_of(out):
    p=os.path.join(out,'run','perf.tsv') if os.path.isdir(out) else out
    for l in open(p):
        if l.startswith('# route'): return l.split('\t',1)[1].strip()
        if not l.startswith('#'): return '?'
    return '?'
def runq_invalid(out):
    # runq (11-23) marks a run invalid for contention / throttling / memory pressure / a game that stopped drawing;
    # that verdict is authoritative: result.json status 'invalid' (reason in note) or outside.valid_for_speed false.
    r=os.path.join(out,'result.json')
    try: j=json.load(open(r))
    except (OSError,ValueError): return None
    if j.get('status')=='invalid': return 'runq: '+(j.get('note') or 'invalid')
    if (j.get('outside') or {}).get('valid_for_speed') is False: return 'runq: outside load '+str(j['outside'].get('hot_s'))+' s hot'
    return None
def load(out,skip):
    p=os.path.join(out,'run','perf.tsv') if os.path.isdir(out) else out
    bad=runq_invalid(out) if os.path.isdir(out) else None
    t=[]
    for l in open(p):
        if l[0] in '#f': continue
        a=l.split('\t')
        try:
            if int(a[7])>0: t.append(float(a[1]))
        except (IndexError,ValueError): pass
    if len(t)<200: return None,'too few frames'
    # a short window (Halo 3 drive routes are ~20 s) is shorter than the 60 s skip: cap the skip at a third of the run so frames remain
    skip=min(skip,(t[-1]-t[0])/3e3); s=t[0]+skip*1e3; t=[x for x in t if x>=s]
    if len(t)<2 or t[-1]<=t[0]: return None,'too few frames'
    fps=(len(t)-1)/((t[-1]-t[0])/1e3)
    bins=[];i=0
    while t[0]+(i+1)*60e3<=t[-1]:
        n=sum(1 for x in t if t[0]+i*60e3<=x<t[0]+(i+1)*60e3); bins.append(n/60); i+=1
    if bad: return fps,bad
    if bins and min(bins)<0.6*st.median(bins): return fps,'collapsed (min 60s bin %.1f vs median %.1f)'%(min(bins),st.median(bins))
    return fps,None
def verdict(a,b,sigma,eff,z=2.5):
    n=min(len(a),len(b)); d=st.mean(b[:n])/st.mean(a[:n])-1
    se=sigma*math.sqrt(2/n)
    if abs(d)>z*se: return ('FASTER' if d>0 else 'SLOWER'),d,se
    if abs(d)+1.96*se<eff: return 'SAME',d,se
    return 'MORE',d,se
def bench_of(out):
    try: j=json.load(open(os.path.join(out,'result.json')))
    except (OSError,ValueError): return None,'no result.json'
    b=j.get('bench')
    if not b: return None,'no bench result (window not reached?)'
    if j.get('status') not in ('done',None): return None,'runq status '+str(j.get('status'))
    if b.get('stall_frames') and b['stall_frames']>0.01*b['frames']: return None,'%d stall frames (guest clock ran on wall time)'%b['stall_frames']
    b=dict(b,solo=j.get('solo'))
    return b,None
def rounds_of(out,b):
    """--rounds: one sample per bench window ('[bench] json' line) of the run's game log, same keys as result.json bench."""
    j=json.load(open(os.path.join(out,'result.json')))
    log=j.get('log') or os.path.join(out,'run','game.log')
    R=[json.loads(l.split('[bench] json ',1)[1]) for l in open(log,errors='replace') if '[bench] json ' in l]
    w=lambda r: r['work'] if 'work' in r else r['instr']-r.get('spin_instr',0)
    o=[]
    for r in R:
        f=r['frames']; d=dict(solo=b.get('solo'),work_m_per_frame=w(r)/f/1e6,spin_m_per_frame=(r['instr']-w(r))/f/1e6,
               cpu_ms_per_frame=r['cpu_ms']/f,gpu_ms_per_frame=r['gpu_ms']/f,fps=r['fps'])
        if r.get('draws'): d.update(draws_per_frame=r['draws']/f,work_per_kdraw=w(r)/r['draws']/1e3)
        o.append(d)
    return o
def bench_verdict(a,b,eff,z=2.5):
    """a, b: per-run costs (lower = faster). Welch se of the relative difference; FASTER/SLOWER/SAME/MORE."""
    ma,mb=st.mean(a),st.mean(b); d=ma/mb-1   # >0: B costs less = faster
    se=math.sqrt(st.variance(a)/len(a)+st.variance(b)/len(b))/mb
    if abs(d)>z*se and abs(d)>0.002: return ('FASTER' if d>0 else 'SLOWER'),d,se
    if abs(d)+1.96*se<eff: return 'SAME',d,se
    return 'MORE',d,se
def code_check(o):
    """gate.py bench writes OUT/code.json ({binary: [__text bytes, md5]}). Same or nearly the same code on both sides = the
    A/B measures noise (12-01: in-build codegen rebuilt B with A's settings, Forza 'won' +14.8% on two builds 112 B apart).
    Returns a refusal reason, or None. --code-ok for A/Bs that change config only or one small function."""
    C={}
    for side,lst in (('A',o.a),('B',o.b)):
        for out in lst:
            try: C.setdefault(side,[]).append(json.load(open(os.path.join(out,'code.json'))))
            except (OSError,ValueError): print('code check: skipped (%s has no code.json; gate.py before 12-01)'%out); return None
    a,b=C['A'][0],C['B'][0]
    for side in 'AB':
        if any(c!=C[side][0] for c in C[side]): print('code check: WARNING the %s runs are not all one build'%side)
    for k in sorted(set(a)|set(b)):
        if a.get(k)!=b.get(k): print('code %s: __text %s -> %s bytes'%(k,a.get(k,['-'])[0],b.get(k,['-'])[0]))
    if a==b: why='A and B are the same code: every binary\'s __text is byte-identical'
    elif all(abs(b[k][0]-a[k][0])<=1e-4*a[k][0] for k in a if k in b): why='A and B code nearly the same: every __text within 0.01% in size; check B was built with the change (no in-build codegen rerun)'
    else: return None
    if o.code_ok: print('code check: '+why+' (--code-ok: judged anyway)'); return None
    return why+'; pass --code-ok if that is intended'
def main_bench(o):
    S={'A':[],'B':[]}
    for side,lst in (('A',o.a),('B',o.b)):
        for out in lst:
            b,bad=bench_of(out)
            print(side,out,('work %.1f M/frame (%s/1000 draws) spin %.1f gpu %.3f ms/frame fps %.1f rounds %s'%(b['work_m_per_frame'],b.get('work_per_kdraw','-'),b['spin_m_per_frame'],b['gpu_ms_per_frame'],b['fps'],b.get('round_work_m','-'))) if b else '-',('INVALID: '+bad) if bad else 'ok')
            if b and o.rounds:
                rs=rounds_of(out,b)
                for i,r in enumerate(rs): print('  %s round %d work %.2f M/frame (%s/1000 draws)'%(side,i+1,r['work_m_per_frame'],'%.2f'%r['work_per_kdraw'] if 'work_per_kdraw' in r else '-'))
                S[side]+=rs
            elif b: S[side].append(b)
    if len(S['A'])<2 or len(S['B'])<2: print('VERDICT RERUN (need >= 2 valid bench runs per side)'); return 2
    bad=code_check(o)
    if bad: print('VERDICT RERUN ('+bad+')'); return 2
    if o.rounds: print('samples = bench windows (--rounds): windows in one boot are NOT independent launches (11-28: round cv ~5% vs launch-mean cv 0.8%, NFSMW round 1 ~15% high); use for noise inside a build, never as the A/B verdict')
    worst=0
    # work per 1000 draws cancels scene content (draws/frame differ ~5% between boots); a change that adds or removes
    # draws is judged on work per frame instead (--per-frame).
    kd=not o.per_frame and all(x.get('work_per_kdraw') for x in S['A']+S['B'])
    keys=[('work_per_kdraw','CPU work per 1000 draws')] if kd else [('work_m_per_frame','CPU work per frame')]
    if kd:
        da=st.mean(x['draws_per_frame'] for x in S['A']); db=st.mean(x['draws_per_frame'] for x in S['B'])
        print('draws/frame: A %.0f B %.0f (%+.1f%%)'%(da,db,100*(db/da-1)))
    # GPU ms/frame moves with load (6.7-10.2 ms in 3-at-once runs): judged only when every run had the machine alone
    if all(x.get('solo') for x in S['A']+S['B']): keys.append(('gpu_ms_per_frame','GPU time'))
    else: print('GPU time: not judged (needs --solo runs on both sides)')
    for key,lab in keys:
        a=[x[key] for x in S['A']]; b=[x[key] for x in S['B']]
        v,d,se=bench_verdict(a,b,o.min_effect)
        print('%s: A %.2f (cv %.2f%%) B %.2f (cv %.2f%%) -> %s delta %+.2f%% se %.2f%%'%(lab,st.mean(a),100*st.stdev(a)/st.mean(a),st.mean(b),100*st.stdev(b)/st.mean(b),v,100*d,100*se))
        worst=max(worst,3 if v=='MORE' else 0)
    # real targets of CPU-time changes (wait loops): reported, never part of the exit code. lower = better, except fps.
    for key,lab,low in (('spin_m_per_frame','spin M instr/frame',1),('cpu_ms_per_frame','CPU ms/frame',1),('fps','fps',0),('gpu_ms_per_frame','GPU ms/frame',1)):
        a=[x[key] for x in S['A'] if x.get(key) is not None]; b=[x[key] for x in S['B'] if x.get(key) is not None]
        if len(a)<2 or len(b)<2 or not st.mean(b) or not st.mean(a): continue
        v,d,se=bench_verdict(a,b,o.min_effect) if low else bench_verdict(b,a,o.min_effect)
        print('(info) %s: A %.3f B %.3f -> %s delta %+.2f%% se %.2f%%'%(lab,st.mean(a),st.mean(b),v,100*d,100*se))
    return worst
if __name__=='__main__':
    ap=argparse.ArgumentParser(); ap.add_argument('--a',nargs='+',required=True); ap.add_argument('--b',nargs='+',required=True)
    ap.add_argument('--sigma',type=float,default=None); ap.add_argument('--min-effect',type=float,default=0.015)
    ap.add_argument('--max-pairs',type=int,default=3); ap.add_argument('--skip',type=float,default=60)
    ap.add_argument('--per-frame',action='store_true',help='bench: judge CPU work per frame, not per 1000 draws (for changes that add or remove draws)')
    ap.add_argument('--rounds',action='store_true',help='bench: every bench window (boot_test --reps N / bench_rounds) is one sample, not the run mean')
    ap.add_argument('--code-ok',action='store_true',help='bench: judge even when A and B hold the same or nearly the same code (config-only or one-function A/Bs)')
    ap.add_argument('--bench',action='store_true',help='deterministic bench runs: CPU work and GPU time, statistics over N runs')
    o=ap.parse_args(); A=[];B=[]
    if o.bench: sys.exit(main_bench(o))
    for side,lst,acc in (('A',o.a,A),('B',o.b,B)):
        for out in lst:
            f,bad=load(out,o.skip); print(side,out,'%.2f'%f if f else '-',('INVALID: '+bad) if bad else 'ok')
            if not bad: acc.append(f)
    routes={route_of(x) for x in o.a+o.b}
    if len(routes)!=1: print('VERDICT RERUN (routes differ: %s)'%sorted(routes)); sys.exit(2)
    r=routes.pop()
    if o.sigma is None:
        if r not in SIGMA: print('VERDICT RERUN (route %r has no measured noise; legacy routes vary 5-15%%, use a template route)'%r); sys.exit(2)
        o.sigma=SIGMA[r]
    n=min(len(A),len(B))
    if n==0: print('VERDICT RERUN (no valid pair)'); sys.exit(2)
    v,d,se=verdict(A,B,o.sigma,o.min_effect)
    if v=='MORE' and n>=o.max_pairs: v='SAME-WITHIN-NOISE'
    print('VERDICT %s delta %+.2f%% se %.2f%% pairs %d'%(v,100*d,100*se,n)); sys.exit(0 if v!='MORE' else 3)
