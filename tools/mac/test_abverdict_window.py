#!/usr/bin/env python3
"""Regression: abverdict.load on a ~20 s window (Halo 3 drive routes) must not IndexError. Run: python3 abverdict_window_test.py"""
import os,sys,tempfile
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import abverdict
def mk(d,secs,fps):
    os.makedirs(d+'/run'); f=open(d+'/run/perf.tsv','w')
    f.write('# route\trecorded.route\nframe\tt_ms\tframe_ms\tcpu_ms\tgpu_ms\tpresent_wait_ms\tcompile_ms\tdraws\n')
    for i in range(int(secs*fps)): f.write('%d\t%.3f\t-\t-\t-\t-\t-\t1\n'%(i,1000.0*i/fps))
    f.close(); return d
t=tempfile.mkdtemp()
f,bad=abverdict.load(mk(t+'/s20',20,30),60); assert bad is None and abs(f-30)<0.5,(f,bad)       # 20 s window < skip
f,bad=abverdict.load(mk(t+'/s5',5,30),60); assert f is None and bad=='too few frames'              # < 200 frames: refused, not a crash
f,bad=abverdict.load(mk(t+'/s200',200,30),60); assert bad is None and abs(f-30)<0.5                # long runs unchanged (skip 60 s)
print('abverdict window test PASS')
