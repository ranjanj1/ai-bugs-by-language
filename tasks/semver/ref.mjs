import fs from 'fs';
class Bad extends Error{}const bad=()=>{throw new Bad()};
const isNum=s=>/^(0|[1-9]\d*)$/.test(s);const idOk=(s,b)=>/^[0-9A-Za-z-]+$/.test(s)&&(b||!/^\d+$/.test(s)||isNum(s));
function tail(s){let b=null,p=null;let i=s.indexOf('+');if(i>=0){b=s.slice(i+1);s=s.slice(0,i);if(!b.split('.').every(x=>idOk(x,true)))bad();}i=s.indexOf('-');if(i>=0){p=s.slice(i+1);s=s.slice(0,i);if(!p.split('.').every(x=>idOk(x,false)))bad();}return[s,p,b!==null];}
function num(s){if(!isNum(s)||s.length>30)bad();return BigInt(s);}
function ver(t){const[s,p]=tail(t);const a=s.split('.');if(a.length!==3)bad();return{n:a.map(num),p:p===null?null:p.split('.'),t};}
function cmp(a,b){for(let i=0;i<3;i++)if(a.n[i]!==b.n[i])return a.n[i]<b.n[i]?-1:1;if(!a.p||!b.p)return a.p?-1:b.p?1:0;for(let i=0;i<a.p.length&&i<b.p.length;i++){const x=a.p[i],y=b.p[i],nx=/^\d+$/.test(x),ny=/^\d+$/.test(y);if(nx!==ny)return nx?-1:1;if(nx){const d=BigInt(x)-BigInt(y);if(d)return d<0n?-1:1;}else if(x!==y)return x<y?-1:1;}return Math.sign(a.p.length-b.p.length);}
function part(t){if(t[0]==='v')t=t.slice(1);const[s,p,hb]=tail(t);const a=s.split('.');if(a.length>3)bad();const n=[];let open=true;for(const x of a){if(/^[xX*]$/.test(x)){open=false;continue;}const v=num(x);if(open)n.push(v);}if((p!==null||hb)&&(a.length<3||n.length<3))bad();return{n,p:p===null?null:p.split('.')};}
const V=(n,p)=>({n:[0,1,2].map(i=>n[i]??0n),p});const up=n=>V([...n.slice(0,-1),n.at(-1)+1n],['0']);
function conds(op,x){const n=x.n,full=n.length===3,lo=V(n,full?x.p:null);if(!n.length)return op==='>'||op==='<'?[['none']]:[];
 switch(op){case'':case'=':return full?[['=',lo]]:[['>=',lo],['<',up(n)]];case'>=':return[['>=',lo]];case'<':return[['<',full?lo:V(n,['0'])]];case'>':return full?[['>',lo]]:[['>=',V(up(n).n,null)]];case'<=':return full?[['<=',lo]]:[['<',up(n)]];case'~':return[['>=',lo],['<',up(n.slice(0,2))]];}
 let k=n.findIndex(v=>v>0n);if(k<0)k=n.length-1;return[['>=',lo],['<',up(n.slice(0,k+1))]];}
function range(s){return s.split('||').map(alt=>{const w=alt.split(' ').filter(x=>x);const C=[],T=[];const tag=x=>{if(x.p)T.push(x.n.join('.'));};
 for(let i=0;i<w.length;){const m=/^(>=|<=|[><=~^]?)([^]*)$/.exec(w[i]);let op=m[1],r=m[2];
  if(!op&&w[i+1]==='-'&&i+2<w.length){const a=part(w[i]),b=part(w[i+2]);tag(a);tag(b);if(a.n.length)C.push(['>=',V(a.n,a.n.length===3?a.p:null)]);if(b.n.length===3)C.push(['<=',V(b.n,b.p)]);else if(b.n.length)C.push(['<',up(b.n)]);i+=3;continue;}
  if(op&&r===''){i++;if(i>=w.length)bad();r=w[i];}
  const x=part(r);tag(x);C.push(...conds(op,x));i++;}
 return{C,T};});}
const F={'=':c=>c===0,'<':c=>c<0,'<=':c=>c<=0,'>':c=>c>0,'>=':c=>c>=0};
const fits=(v,R)=>R.some(({C,T})=>(!v.p||T.includes(v.n.join('.')))&&C.every(([o,w])=>o!=='none'&&F[o](cmp(v,w))));
const DB=new Map();const get=n=>DB.get(n)??[];
const deps=s=>s.split(';').map(d=>{d=d.replace(/^ +| +$/g,'');const i=d.indexOf(' ');return i<0?[d,range('')]:[d.slice(0,i),range(d.slice(i+1))];});
function solve(req){const ch=new Map();function rec(dem){const n=[...dem.keys()].filter(k=>!ch.has(k)).sort()[0];if(n===undefined)return true;
 for(const c of get(n)){if(!dem.get(n).every(r=>fits(c.v,r)))continue;ch.set(n,c);const nd=new Map([...dem].map(([k,x])=>[k,[...x]]));for(const[m,r]of c.d)nd.has(m)?nd.get(m).push(r):nd.set(m,[r]);
  if([...nd].every(([m,rs])=>ch.has(m)?rs.every(r=>fits(ch.get(m).v,r)):get(m).some(q=>rs.every(r=>fits(q.v,r))))&&rec(nd))return true;ch.delete(n);}return false;}
 const dem=new Map();for(const[n,r]of req)dem.has(n)?dem.get(n).push(r):dem.set(n,[r]);return rec(dem)?[...ch.keys()].sort().map(k=>k+' '+ch.get(k).v.t).join(', '):'NONE';}
function run(l){const i=l.indexOf(' '),c=l.slice(0,i),a=l.slice(i+1);const sp=s=>s.split(' ').filter(x=>x);
 switch(c){case'CMP':{const[x,y]=sp(a).map(ver);return''+cmp(x,y);}case'SORT':return sp(a).map(ver).sort(cmp).map(v=>v.t).join(' ');case'FIT':{const j=a.lastIndexOf(' : ');const R=range(a.slice(0,j));return sp(a.slice(j+3)).map(ver).filter(v=>fits(v,R)).map(v=>v.t).join(' ')||'-';}
 case'BEST':{const j=a.indexOf(' ');const n=j<0?a:a.slice(0,j);const R=range(j<0?'':a.slice(j+1));return get(n).find(x=>fits(x.v,R))?.v.t??'-';}case'SOLVE':return solve(deps(a));}
 const m=/^(\S+) (\S+)([^]*)$/.exec(a);const v=ver(m[2]);const d=m[3].trim()?deps(m[3]):[];const L=[...get(m[1])];let k=L.findIndex(x=>cmp(x.v,v)<=0);if(k<0)k=L.length;L.splice(k,0,{v,d});DB.set(m[1],L);return null;}
const out=[];for(const l of fs.readFileSync(0,'utf8').split('\n')){if(!l)continue;try{const r=run(l);if(r!==null)out.push(r);}catch(e){if(!(e instanceof Bad))throw e;out.push('BAD');}}console.log(out.join('\n'));
