// independent: JS BigInt, undo-log instead of snapshots, checks gathered as ordered predicates
import fs from 'fs';
const cur=new Map(),acc=new Map(),rate=new Map();const stack=[];let log=null;
const out=[];
const setm=(m,k,v)=>{ if(log) {const had=m.has(k),old=m.get(k);log.push(()=>had?m.set(k,old):m.delete(k));} m.set(k,v); };
const setbal=(a,v)=>{ if(log){const o=a.bal;log.push(()=>{a.bal=o});} a.bal=v; };
const isName=s=>/^[A-Za-z0-9]{1,12}$/.test(s),isCode=s=>/^[A-Z]{3}$/.test(s),isAmt=s=>/^\d+(\.\d+)?$/.test(s);
const P=n=>10n**BigInt(n);
function fail(x){throw {r:x}}
const ok=(c,r='SYNTAX')=>{if(!c)fail(r)};
function half(n,d){ let neg=false; if(n<0n){n=-n;neg=!neg} if(d<0n){d=-d;neg=!neg} let q=n/d,r=n-q*d; const c=r*2n; if(c>d||(c===d&&q%2n===1n))q++; return neg?-q:q;}
function units(s,d,zero){ const [i,f0='']=s.split('.'); const f=f0.replace(/0+$/,''); ok(f.length<=d,'AMOUNT'); const v=BigInt(i+f)*P(d-f.length); ok(zero||v>0n,'AMOUNT'); return v;}
function frac(s,max){const [i,f='']=s.split('.'); ok(f.length<=max); return [BigInt(i+f),P(f.length)];}
function show(v,d){const n=v<0n; let s=(n?-v:v).toString(); if(d){s=s.padStart(d+1,'0'); s=s.slice(0,s.length-d)+'.'+s.slice(s.length-d);} return (n?'-':'')+s;}
const A=n=>{ok(acc.has(n),'UNKNOWN');return acc.get(n)};
const pay=(a,v)=>ok(a.bal-v>=-a.lim,'FUNDS');
const H={
 CUR(f){ok(f.length===2&&isCode(f[0])&&/^[0-8]$/.test(f[1]));ok(!cur.has(f[0]),'EXISTS');setm(cur,f[0],+f[1]);},
 ACC(f){ok((f.length===2||f.length===3)&&isName(f[0])&&isCode(f[1])&&(f.length<3||isAmt(f[2])));ok(!acc.has(f[0]),'EXISTS');ok(cur.has(f[1]),'UNKNOWN');setm(acc,f[0],{c:f[1],lim:f.length===3?units(f[2],cur.get(f[1]),true):0n,bal:0n});},
 RATE(f){ok(f.length===3&&isCode(f[0])&&isCode(f[1])&&isAmt(f[2]));const r=frac(f[2],20);ok(r[0]>0n);ok(cur.has(f[0])&&cur.has(f[1]),'UNKNOWN');setm(rate,f[0]+f[1],r);},
 DEP(f){ok(f.length===2&&isName(f[0])&&isAmt(f[1]));const a=A(f[0]);setbal(a,a.bal+units(f[1],cur.get(a.c)));},
 WD(f){ok(f.length===2&&isName(f[0])&&isAmt(f[1]));const a=A(f[0]);const v=units(f[1],cur.get(a.c));pay(a,v);setbal(a,a.bal-v);},
 XFER(f){ok(f.length===3&&isName(f[0])&&isName(f[1])&&isAmt(f[2]));const a=A(f[0]),b=A(f[1]);let n=1n,d=1n;
  if(a.c!==b.c){ if(rate.has(a.c+b.c))[n,d]=rate.get(a.c+b.c); else if(rate.has(b.c+a.c))[d,n]=rate.get(b.c+a.c); else fail('NORATE'); }
  const v=units(f[2],cur.get(a.c));pay(a,v);const w=half(v*n*P(cur.get(b.c)),d*P(cur.get(a.c)));setbal(a,a.bal-v);setbal(b,b.bal+w);},
 SPLIT(f){ok(f.length>=3&&isName(f[0])&&isAmt(f[1]));const L=f.slice(2).map(x=>{const m=/^([A-Za-z0-9]{1,12}):(\d{1,12})$/.exec(x);ok(m);return [m[1],BigInt(m[2])]});
  const a=A(f[0]);const B=L.map(([n,w])=>[A(n),w]);ok(B.every(([b])=>b.c===a.c),'CURRENCY');const v=units(f[1],cur.get(a.c));const T=B.reduce((s,[,w])=>s+w,0n);ok(T>0n,'WEIGHT');pay(a,v);
  const s=B.map(([b,w],i)=>({b,i,q:v*w/T,r:v*w%T}));let left=v-s.reduce((x,y)=>x+y.q,0n);
  for(const e of [...s].sort((x,y)=>x.r===y.r?x.i-y.i:(x.r>y.r?-1:1))){if(left>0n){e.q++;left--;}}
  setbal(a,a.bal-v);for(const e of s)setbal(e.b,e.b.bal+e.q);},
 INT(f){ok(f.length===2&&isName(f[0])&&/^-?\d+(\.\d+)?$/.test(f[1]));const neg=f[1][0]==='-';const [n,d]=frac(neg?f[1].slice(1):f[1],10);const a=A(f[0]);setbal(a,a.bal+half(a.bal*n*(neg?-1n:1n),d*100n));},
 BAL(f){ok(f.length===1&&isName(f[0]));const a=A(f[0]);return show(a.bal,cur.get(a.c));},
 TOTAL(f){ok(f.length===1&&isCode(f[0]));ok(cur.has(f[0]),'UNKNOWN');let s=0n;for(const a of acc.values())if(a.c===f[0])s+=a.bal;return show(s,cur.get(f[0]));},
 BEGIN(f){ok(f.length===0);stack.push(log=[]);},
 COMMIT(f){ok(f.length===0);ok(stack.length,'UNKNOWN');const l=stack.pop();log=stack.at(-1)??null;if(log)log.push(...l);},
 ROLLBACK(f){ok(f.length===0);ok(stack.length,'UNKNOWN');const l=stack.pop();for(let i=l.length-1;i>=0;i--)l[i]();log=stack.at(-1)??null;},
};
for(const line of fs.readFileSync(0,'utf8').split('\n')){ if(!line)continue; const f=line.split(' ');
 try{ ok(Object.hasOwn(H,f[0])); out.push(H[f[0]](f.slice(1))??'OK'); }catch(e){ if(!e.r)throw e; out.push('ERR '+e.r);} }
console.log(out.join('\n'));
