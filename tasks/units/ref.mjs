import fs from 'fs';
class Er extends Error{constructor(k){super(k);this.k=k;}}const die=k=>{throw new Er(k)};
const g=(a,b)=>{a=a<0n?-a:a;while(b)[a,b]=[b,a%b];return a;};const abs=a=>a<0n?-a:a;
const fr=(n,d=1n)=>{if(d<0n){n=-n;d=-d;}const k=g(n,d)||1n;return{n:n/k,d:d/k};};
const mul=(a,b)=>fr(a.n*b.n,a.d*b.d),divi=(a,b)=>fr(a.n*b.d,a.d*b.n),addf=(a,b)=>fr(a.n*b.d+b.n*a.d,a.d*b.d),neg=a=>({n:-a.n,d:a.d}),cmp=(a,b)=>{const x=a.n*b.d-b.n*a.d;return x<0n?-1:x>0n?1:0;};
const BASE=['m','kg','s','A','K','mol','bit'];const ZERO=fr(0n),ONE=fr(1n);const dz=()=>BASE.map(()=>ZERO);
const U=new Map(BASE.map((b,i)=>[b,{v:ONE,d:BASE.map((_,j)=>i===j?ONE:ZERO)}])),PX=new Map(),VAR=new Map();
const deq=(a,b)=>a.every((x,i)=>cmp(x,b[i])===0);
function lex(s){const re=/ *(?:(\d+(?:\.\d+)?(?:e[+-]?\d+)?)|(\$[A-Za-z]+)|([A-Za-z]+)|([-+*\/^()=,]))/y;s=s.replace(/ +$/,'');const o=[];let i=0;while(i<s.length){re.lastIndex=i;const m=re.exec(s);if(!m)die('SYNTAX');o.push(m[1]!==undefined?['n',m[1]]:m[2]?['v',m[2]]:m[3]?['w',m[3]]:['o',m[4]]);i=re.lastIndex;}o.push(['e','']);return o;}
const one=n=>{if(U.has(n))return U.get(n);for(let k=n.length-1;k>0;k--){const p=PX.get(n.slice(0,k)),u=U.get(n.slice(k));if(p&&u)return{v:mul(p,u.v),d:u.d};}return null;};
const unit=n=>one(n)??(n.length>1&&n.endsWith('s')?one(n.slice(0,-1)):null);
const numF=s=>{const m=/^(\d+)(?:\.(\d+))?(?:e([+-]?\d+))?$/.exec(s);let e=BigInt(m[3]??0)-BigInt((m[2]??'').length);const c=BigInt(m[1]+(m[2]??''));return e>=0n?fr(c*10n**e):fr(c,10n**-e);};
let T,p,bad;const is=(k,...v)=>T[p][0]===k&&v.includes(T[p][1]);const op=(...v)=>is('o',...v)?T[p++][1]:null;const need=v=>op(v)??die('SYNTAX');
function sum(){let a=prod(),o;while((o=op('+','-')))((x,y,s)=>{a=()=>{const l=x(),r=y();if(!deq(l.d,r.d))die('DIMENSION');return{v:addf(l.v,s==='+'?r.v:neg(r.v)),d:l.d};};})(a,prod(),o);return a;}
const M=(x,y)=>()=>{const l=x(),r=y();return{v:mul(l.v,r.v),d:l.d.map((e,i)=>addf(e,r.d[i]))};};const D=(x,y)=>()=>{const l=x(),r=y();if(r.v.n===0n)die('DIVZERO');return{v:divi(l.v,r.v),d:l.d.map((e,i)=>addf(e,neg(r.d[i])))};};
function prod(){let a=fac();for(;;){let o=op('*','/');if(!o&&is('w','per')){p++;o='/';}if(!o)return a;const b=fac();a=o==='*'?M(a,b):D(a,b);}}
function fac(){const o=op('-','+');if(o){const e=fac();return o==='-'?()=>{const x=e();return{v:neg(x.v),d:x.d};}:e;}let a=pw();while(T[p][0]==='v'||(T[p][0]==='w'&&!is('w','per','IN'))||is('o','('))a=M(a,pw());if(T[p][0]==='n')die('SYNTAX');return a;}
function pw(){const a=atom();if(!op('^'))return a;const wh=()=>{const s=!!op('-');if(T[p][0]!=='n'||!/^\d+$/.test(T[p][1]))die('SYNTAX');const v=BigInt(T[p++][1]);return s?-v:v;};let e;if(op('(')){const n=wh();need('/');if(T[p][0]!=='n'||!/^\d*[1-9]\d*$/.test(T[p][1]))die('SYNTAX');e=fr(n,BigInt(T[p++][1]));need(')');}else e=fr(wh());return pow(a,e);}
function root(n,q){let lo=0n,hi=1n;while(hi**q<=n)hi*=2n;while(lo<hi-1n){const m=(lo+hi)/2n;if(m**q<=n)lo=m;else hi=m;}return lo**q===n?lo:null;}
const pow=(a,e)=>()=>{const x=a();if(x.v.n===0n&&e.n<0n)die('DIVZERO');const d=x.d.map(y=>mul(y,e));let v=x.v;if(e.d!==1n){if(v.n<0n&&e.d%2n===0n)die('DOMAIN');const n=root(abs(v.n),e.d),m=root(v.d,e.d);if(n===null||m===null)die('IRRATIONAL');v=fr(v.n<0n?-n:n,m);}return{v:e.n>=0n?fr(v.n**e.n,v.d**e.n):fr(v.d**-e.n,v.n**-e.n),d};};
function atom(){const [k,v]=T[p++];if(k==='n'){const f=numF(v);return()=>({v:f,d:dz()});}if(k==='v'){const x=VAR.get(v);if(!x)bad=true;return()=>x;}
 if(k==='w'){if((v==='sqrt'||v==='abs')&&is('o','(')){p++;const e=sum();need(')');return v==='sqrt'?pow(e,fr(1n,2n)):()=>{const x=e();return{v:fr(abs(x.v.n),x.v.d),d:x.d};};}if(v==='per'||v==='IN')die('SYNTAX');const u=unit(v);if(!u)bad=true;return()=>u;}
 if(k==='o'&&v==='('){const e=sum();need(')');return e;}die('SYNTAX');}
// rounding to 12 digits, half even -> [digits BigInt n, exp] value n*10^exp
function sig(v){if(v.n===0n)return[0n,0];const n=abs(v.n);let x=n.toString().length-v.d.toString().length;const ge=k=>k>=0?n>=v.d*10n**BigInt(k):n*10n**BigInt(-k)>=v.d;while(ge(x+1))x++;while(!ge(x))x--;let a=n,b=v.d;const s=x-11;if(s>=0)b*=10n**BigInt(s);else a*=10n**BigInt(-s);let q=a/b;const r=2n*(a%b);if(r>b||(r===b&&q%2n===1n))q++;return[v.n<0n?-q:q,s];}
const val=([n,s])=>s>=0?fr(n*10n**BigInt(s)):fr(n,10n**BigInt(-s));
function plain(n,s){const sg=n<0n?'-':'';let t=abs(n).toString();if(s>=0)return sg+t+'0'.repeat(n===0n?0:s);t=t.padStart(-s+1,'0');return(sg+t.slice(0,s)+'.'+t.slice(s)).replace(/\.?0+$/,'');}
function num(v){const [n,s]=sig(v);if(n===0n)return'0';const L=abs(n).toString().length,x=s+L-1;if(x< -6||x>14)return plain(n,-(L-1))+'e'+x;return plain(n,s);}
const plainF=f=>{let k=0,a=f;while(a.d!==1n){a=fr(a.n*10n,a.d);k++;}return plain(a.n,-k);};
const xs=e=>cmp(e,ONE)===0?'':e.d===1n?'^'+e.n:`^(${e.n}/${e.d})`;
function run(l){const i=l.indexOf(' '),w=i<0?l:l.slice(0,i),r=i<0?'':l.slice(i+1);
 if(['UNIT','PREFIX','LET'].includes(w)){const m=/^ *(\$?)([A-Za-z]+) *=(.*)$/.exec(r);if(!m||(m[1]==='$')!==(w==='LET')||m[2].length>12||(!m[1]&&(m[2]==='per'||m[2]==='IN')))die('SYNTAX');const n=m[1]+m[2];T=lex(m[3]);p=0;bad=false;const e=sum();if(T[p][0]!=='e')die('SYNTAX');if(bad||(w==='UNIT'&&U.has(n))||(w==='PREFIX'&&PX.has(n)))die('NAME');const v=e();if(w==='LET')VAR.set(n,v);else if(w==='UNIT')U.set(n,v);else{if(!deq(v.d,dz()))die('DIMENSION');if(v.v.n===0n)die('DIVZERO');PX.set(n,v.v);}return null;}
 if(w!=='SHOW')die('SYNTAX');T=lex(r);p=0;bad=false;const e=sum(),us=[];if(is('w','IN')){p++;do{if(T[p][0]!=='w'||is('w','per','IN'))die('SYNTAX');us.push(T[p++][1]);}while(op(','));}if(T[p][0]!=='e')die('SYNTAX');const q=us.map(unit);if(bad||q.includes(null))die('NAME');const x=e();
 if(!us.length)return[num(x.v),...BASE.map((b,i)=>x.d[i].n===0n?'':b+xs(x.d[i])).filter(s=>s)].join(' ');
 if(q.some(u=>!deq(u.d,x.d)))die('DIMENSION');if(q.some(u=>u.v.n===0n))die('UNITS');if(q.length===1)return num(divi(x.v,q[0].v))+' '+us[0];
 for(let i=0;i+1<q.length;i++){const k=divi(q[i].v,q[i+1].v);if(k.d!==1n||k.n<1n)die('UNITS');}
 const z=divi(x.v,q.at(-1).v);let t=val(sig({n:abs(z.n),d:z.d}));const o=[];for(let i=0;i+1<q.length;i++){const k=divi(q[i].v,q.at(-1).v);const c=t.n/(t.d*k.n);t=addf(t,neg(mul(k,fr(c))));if(c)o.push(c+' '+us[i]);}o.push(plainF(t)+' '+us.at(-1));return(z.n<0n?'-':'')+o.join(' ');}
const out=[];for(const l of fs.readFileSync(0,'utf8').split('\n')){if(!l)continue;try{const r=run(l);if(r!==null)out.push(r);}catch(e){if(!(e instanceof Er))throw e;out.push('ERROR '+e.k);}}console.log(out.join('\n'));
