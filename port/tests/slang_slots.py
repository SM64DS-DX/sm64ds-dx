# slang_slots.py <original .metal files...> -- <entry names...> -- the binding slots of each entry in the original Metal vs
# the Slang-made gen/slang/<entry>.metal (textures, buffers, samplers; the shared samplers 10-15 listed apart)
import sys,re
import os
GEN=os.path.join(os.path.dirname(os.path.abspath(__file__)),'../../build/game/app/gen/slang/')
i=sys.argv.index('--'); srcs=sys.argv[1:i]; names=sys.argv[i+1:]
orig=''.join(open(f).read() for f in srcs)
def sig(text,name,gen):
    m=re.search((r'\[\[(?:kernel|vertex|fragment)\]\][^\n]*?\b' if gen else r'\b(?:kernel|vertex|fragment)\s+[\w<>:, ]+?\s')+re.escape(name)+r'\s*\(',text)
    if not m: return None
    k=m.end(); d=1
    while d: d+= {'(':1,')':-1}.get(text[k],0); k+=1
    s=text[m.end():k-1]
    out={}
    for a in re.split(r',(?![^<>()]*[>)])',s):
        b=re.search(r'\[\[(buffer|texture|sampler|color|stage_in|position|vertex_id|thread_position_in_grid|render_target_array_index)(?:\((\d+)\))?\]\]',a)
        if not b: continue
        kind,idx=b.group(1),b.group(2)
        if kind in('buffer','texture','sampler'):
            ty='tex' if 'texture' in a or 'depth' in a else ('smp' if 'sampler' in a else 'buf')
            out[(kind,int(idx))]=(ty, ' '.join(a.split()))
    return out
bad=0
for n in names:
    o=sig(orig,n,False); g=sig(open(GEN+n+'.metal').read(),n,True)
    if o is None or g is None: print(n,'NOT FOUND',o is None,g is None); bad+=1; continue
    shared={k for k in g if k[0]=='sampler' and 10<=k[1]<=15}
    go={k:v for k,v in g.items() if k not in shared}
    ok = set(o)==set(go) and all(o[k][0]==go[k][0] for k in o)
    print('%-16s %s  slots %s%s'%(n,'OK  ' if ok else 'DIFF',sorted('%s%d'%(k[0][0],k[1]) for k in o),('  + shared samplers '+','.join(str(k[1]) for k in sorted(shared))) if shared else ''))
    if not ok:
        bad+=1
        for k in sorted(set(o)|set(go)): print('     ',k,'orig:',o.get(k,('-',''))[1][:90],'| slang:',go.get(k,('-',''))[1][:90])
sys.exit(1 if bad else 0)
