#!/usr/bin/env python3
# Random texts and commands: compares the PCM and marks of the original
# (reference harness) and of the library.
import random,subprocess,sys,os
# usage: fuzz.py ROOT [SEED [N [RATE]]]
ROOT=sys.argv[1]
R=random.Random(int(sys.argv[2]) if len(sys.argv)>2 else 1)
N=int(sys.argv[3]) if len(sys.argv)>3 else 100
RATE=sys.argv[4] if len(sys.argv)>4 else '22050'
words=['hello','world','the','quick','brown','fox','jumps','over','lazy','dog','Orpheus','speech','synthesiser','is','a','test',
 'cat','monday','Dr','Mr','St','etc','e.g.','USA','NATO','BBC','http','www','email','I','you','we','they','sh','psychology',
 'Bonjour','monsieur','garçon','où','été','Straße','Müller','für','über','señor','niño','año','città','perché','smörgåsbord','Ålesund',
 'københavn','æble','øre','hyvää','päivää','Hääyö','naïve','résumé','coöperate','jalapeño','fiancée']
punct=list(".,;:!?'\"()-/&%$#@*+=<>[]{}~_|\\^`") + ['\r','\n','\t','...','--']
def gen():
    k=R.randint(0,5)
    parts=[]
    for i in range(R.randint(1,25)):
        t=R.random()
        if t<0.55: w=R.choice(words); w=w.upper() if R.random()<0.15 else w
        elif t<0.7: w=str(R.randint(0,10**R.randint(1,9)))
        elif t<0.8: w=R.choice(punct)
        elif t<0.85: w=''.join(chr(R.randint(32,255)) for _ in range(R.randint(1,6)))
        elif t<0.9: w='%d.%d'%(R.randint(0,999),R.randint(0,99))
        elif t<0.95: w=R.choice(['£5','$10','10%','3rd','21st','1/2','12:30','1,000','-5','+44'])
        else: w=''.join(R.choice('aeiouAEIOUbcdfgxzqwy') for _ in range(R.randint(1,12)))
        parts.append(w)
        parts.append(R.choice([' ',' ',' ','  ',', ','. ','\r\n','! ','? ',' - ']))
    s=''.join(parts)
    if R.random()<0.3: s=s.rstrip()
    return s.encode('latin1','replace')
def cmds(n):
    c=[]
    if R.random()<0.8: c.append('0:13=%d'%R.randint(0,10))
    for i in range(R.randint(0,4)):
        p=R.choice([3,15,13,0,0,1,1,2,5,6,4,18,18,19,16,17,14,7,8,9,10,11,12])
        v={3:R.randint(0,15),15:R.randint(0,1),13:R.randint(-1,11),18:R.randint(0,1000),14:R.randint(0,14),4:R.randint(0,300),8:R.randint(0,7),0:R.choice([R.randint(10,700),R.randint(80,200)]),1:R.randint(40,510)}.get(p,R.randint(-150,800))
        c.append('%d:%d=%d'%(R.randint(0,max(0,n-1)),p,v))
    c.sort(key=lambda x:int(x.split(':')[0]))
    return c


HERE=os.path.dirname(os.path.abspath(__file__))
REF=os.path.join(HERE,'harness','ref'); NEW=os.path.join(HERE,'..','orpheus')
T='/tmp/orp_fuzz'
os.makedirs(T,exist_ok=True)
bad=0
for i in range(N):
    t=gen(); c=cmds(len(t))
    open(T+'/t.txt','wb').write(t)
    subprocess.run([REF,'-r',ROOT,'-D',ROOT+'/orpheus/a3s.dll','-R',RATE,'-m',T+'/rm.txt','speak',T+'/r.raw',T+'/t.txt']+c,capture_output=True,timeout=600)
    r2=subprocess.run([NEW,'-d',ROOT+'/orpheus','-r',RATE,'-o',T+'/n.raw','-m',T+'/nm.txt','-f',T+'/t.txt']+c,capture_output=True,timeout=600)
    ok=r2.returncode==0 and all(open(T+'/'+x,'rb').read()==open(T+'/'+y,'rb').read() for x,y in (('r.raw','n.raw'),('rm.txt','nm.txt')))
    if not ok:
        bad+=1
        print('MISMATCH case',i,repr(t[:200]),c)
        open(T+'/bad%d.txt'%bad,'wb').write(t)
    print('case',i,'ok' if ok else 'DIFFERENT',flush=True)
print('done',N,'different',bad)
