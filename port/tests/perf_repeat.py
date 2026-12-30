# perf_repeat.py: two builds' drawing speed compared (SM64DS_PERF_PASS prints nothing in test runs)
# perf_repeat.py OLD NEW REPEAT [rounds] [set] [route] [shots]: wall time of a run drawing `shots` pictures with SM64DS_REPEAT
# (the repeated passes dominate), old and new alternately; then the same with no repeat, to take off the rest
import sys,os,time,statistics,glob
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import golden as g
old,new,rep=sys.argv[1:4]; rounds=int(sys.argv[4]) if len(sys.argv)>4 else 3
sset=sys.argv[5] if len(sys.argv)>5 else 'rt'; route=sys.argv[6] if len(sys.argv)>6 else 'bob'; shots=int(sys.argv[7]) if len(sys.argv)>7 else 60
base=dict(g.ROUTES[route]); fr=base['frames']
S=os.path.join(g.WORK,'perf_repeat')
def one(b,w,rp):
    env=dict(base['env']); 
    if rp: env['SM64DS_REPEAT']=rp
    g.ROUTES[route]=dict(base, env=env, every=1, start=fr-shots)
    d=os.path.join(S,w); os.makedirs(d,exist_ok=True)
    t0=time.time(); g.run_case(b,d,route,sset,os.environ.get('SIZE','1920x1080')); t=time.time()-t0
    for f in glob.glob(os.path.join(d,g.case_name(route,sset),'shot_f*.png')): os.remove(f)
    return t
res={k:[] for k in ('old','new','old0','new0')}
for r in range(rounds):
    res['old'].append(one(old,'old',rep)); res['new'].append(one(new,'new',rep))
res['old0'].append(one(old,'old',None)); res['new0'].append(one(new,'new',None))
m={k:statistics.median(v) for k,v in res.items()}
for k in res: print('%-5s'%k,' '.join('%.2f'%x for x in res[k]),'s')
po=(m['old']-m['old0']); pn=(m['new']-m['new0'])
print('repeated passes: old %.2f s, new %.2f s -> new/old %.3f; per pass per picture: old %.3f ms, new %.3f ms'%(po,pn,pn/po,po/shots/int(rep.split('=')[1].split(',')[0])*1e3/len(rep.split(',')), pn/shots/int(rep.split('=')[1].split(',')[0])*1e3/len(rep.split(','))))
