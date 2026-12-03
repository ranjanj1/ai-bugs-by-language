// second reference: compiles each expression to a closure over an environment; BigInt numbers; errors collected with lowest priority kept
import fs from 'fs';
const KW=new Set('SELECT DISTINCT FROM WHERE GROUP BY HAVING ORDER LIMIT OFFSET JOIN LEFT ON AS AND OR NOT IS NULL IN BETWEEN LIKE CASE WHEN THEN ELSE END ASC DESC COALESCE LENGTH UPPER ABS COUNT SUM MIN MAX TABLE INSERT VALUES'.split(' '));
const PR={SYNTAX:0,NAME:1,TYPE:2,RANGE:3};class Er extends Error{constructor(k){super(k);this.k=k;}}
const die=k=>{throw new Er(k)};const MX=(1n<<63n)-1n,MN=-(1n<<63n);const rng=v=>v<MN||v>MX?die('RANGE'):v;
function lex(s){const o=[];const re=/ *(?:(\d+)|([A-Za-z]\w*)|'((?:[^']|'')*)'|(<>|<=|>=|\|\||[=<>+\-*\/%(),.]))/uy;s=s.replace(/ +$/,'');let i=0;while(i<s.length){re.lastIndex=i;const m=re.exec(s);if(!m)die('SYNTAX');if(m[1]!==undefined)o.push(['n',BigInt(m[1])]);else if(m[2]!==undefined)o.push(KW.has(m[2].toUpperCase())?['k',m[2].toUpperCase()]:['i',m[2]]);else if(m[3]!==undefined)o.push(['s',m[3].replaceAll("''","'")]);else o.push(['o',m[4]]);i=re.lastIndex;}o.push(['e','']);return o;}
let T,p;const pk=(k,...v)=>T[p][0]===k&&v.includes(T[p][1]);const op=(...v)=>pk('o',...v)?T[p++][1]:null;const kw=(...v)=>pk('k',...v)?T[p++][1]:null;const need=x=>x??die('SYNTAX');
const id=()=>T[p][0]==='i'?T[p++][1]:die('SYNTAX');const key=(a,b)=>T.slice(a,b).map(x=>x[0]+x[1]).join('\u0001');
const node=(st,t,kids,x={})=>({t,k:kids,key:key(st,p),...x});
function expr(){const st=p;let a=andE();while(kw('OR')){const b=andE();a=node(st,'or',[a,b]);}return a;}
function andE(){const st=p;let a=notE();while(kw('AND')){const b=notE();a=node(st,'and',[a,b]);}return a;}
function notE(){const st=p;if(kw('NOT')){const e=notE();return node(st,'not',[e]);}return pred();}
function pred(){const st=p;const a=add();const o=op('=','<>','<','<=','>','>=');if(o){const b=add();return node(st,'cmp',[a,b],{o});}
 if(kw('IS')){const n=!!kw('NOT');need(kw('NULL'));return node(st,'isn',[a],{n});}
 const n=!!kw('NOT');if(kw('IN')){need(op('('));const L=[a,expr()];while(op(','))L.push(expr());need(op(')'));return node(st,'in',L,{n});}
 if(kw('BETWEEN')){const x=add();need(kw('AND'));const y=add();return node(st,'btw',[a,x,y],{n});}
 if(kw('LIKE')){const x=add();return node(st,'like',[a,x],{n});}
 if(n)die('SYNTAX');return a;}
function add(){const st=p;let a=mul(),o;while((o=op('+','-','||'))){const b=mul();a=node(st,'ar',[a,b],{o});}return a;}
function mul(){const st=p;let a=sg(),o;while((o=op('*','/','%'))){const b=sg();a=node(st,'ar',[a,b],{o});}return a;}
function sg(){const st=p;if(op('-')){const e=sg();return node(st,'neg',[e]);}return prim();}
function prim(){const st=p;const [k,v]=T[p++];if(k==='n'){if(v>MX)die('SYNTAX');return node(st,'lit',[],{v});}if(k==='s')return node(st,'lit',[],{v});
 if(k==='o'&&v==='('){const e=expr();need(op(')'));return node(st,'par',[e]);}
 if(k==='i'){if(op('.')){const c=id();return node(st,'col',[],{a:v,c});}return node(st,'col',[],{a:null,c:v});}
 if(k==='k'){if(v==='NULL')return node(st,'lit',[],{v:null});
  if(v==='CASE'){const L=[];let n=0;while(kw('WHEN')){const c=expr();need(kw('THEN'));L.push(c,expr());n++;}if(!n)die('SYNTAX');let el=false;if(kw('ELSE')){L.push(expr());el=true;}need(kw('END'));return node(st,'case',L,{n,el});}
  if(['COUNT','SUM','MIN','MAX'].includes(v)){need(op('('));if(v==='COUNT'&&op('*')){need(op(')'));return node(st,'agg',[],{f:'*'});}const d=v==='COUNT'&&!!kw('DISTINCT');const e=expr();need(op(')'));return node(st,'agg',[e],{f:v,d});}
  if(['COALESCE','LENGTH','UPPER','ABS'].includes(v)){need(op('('));const L=[expr()];while(op(','))L.push(expr());need(op(')'));if(v!=='COALESCE'&&L.length>1)die('SYNTAX');return node(st,'fn',L,{f:v});}}
 die('SYNTAX');}
const has=e=>e.t==='agg'||e.k.some(has);
function noAgg(e,ok){if(e.t==='agg'){if(!ok||e.k.some(has))die('SYNTAX');return;}e.k.forEach(x=>noAgg(x,ok));}
const tabs=new Map();
const cpcmp=(a,b)=>{const x=[...a],y=[...b];for(let i=0;i<x.length&&i<y.length;i++){const d=x[i].codePointAt(0)-y[i].codePointAt(0);if(d)return d<0?-1:1;}return Math.sign(x.length-y.length);};
const cmp=(a,b)=>{const s=typeof a==='string',t=typeof b==='string';if(s!==t)return s?1:-1;if(s)return cpcmp(a,b);return a<b?-1:a>b?1:0;};
const truth=v=>v===null?null:typeof v==='string'?die('TYPE'):v!==0n;const bi=b=>b===null?null:b?1n:0n;
const AND=(a,b)=>a===false||b===false?false:a===null||b===null?null:true;const OR=(a,b)=>a===true||b===true?true:a===null||b===null?null:false;const NOT=a=>a===null?null:!a;
const C={'=':x=>x===0,'<>':x=>x!==0,'<':x=>x<0,'<=':x=>x<=0,'>':x=>x>0,'>=':x=>x>=0};const cc=(o,a,b)=>a===null||b===null?null:C[o](cmp(a,b));
function like(s,q){const a=[...s],b=[...q];let S=new Set([0]);const cl=()=>{for(const j of S)if(b[j]==='%')S.add(j+1);};cl();for(const c of a){const N=new Set();for(const j of S){if(b[j]==='%')N.add(j);else if(b[j]==='_'||b[j]===c)N.add(j+1);}S=N;cl();}return S.has(b.length);}
const vk=v=>v===null?'N':typeof v==='string'?'s'+v.length+':'+v:'n'+v;
function run(line){T=lex(line);p=0;need(kw('SELECT'));const dist=!!kw('DISTINCT');let items=null;
 if(!op('*')){items=[];do{const e=expr();items.push({e,n:kw('AS')?id():null});}while(op(','));}
 need(kw('FROM'));const sr=()=>{const t=id();return{t,a:kw('AS')?id():t};};const S=[{...sr(),on:null,l:false}];
 for(;;){const l=!!kw('LEFT');if(kw('JOIN')){const s=sr();need(kw('ON'));S.push({...s,on:expr(),l});}else if(l)die('SYNTAX');else break;}
 const where=kw('WHERE')?expr():null;const list=()=>{const L=[expr()];while(op(','))L.push(expr());return L;};
 let group=null;if(kw('GROUP')){need(kw('BY'));group=list();}const hav=kw('HAVING')?expr():null;const ord=[];if(kw('ORDER')){need(kw('BY'));do{const e=expr();ord.push({e,d:kw('ASC','DESC')==='DESC'});}while(op(','));}
 const num=()=>T[p][0]==='n'&&T[p][1]<=MX?T[p++][1]:die('SYNTAX');let lim=null,off=0n;if(kw('LIMIT')){lim=num();if(kw('OFFSET'))off=num();}if(T[p][0]!=='e')die('SYNTAX');
 S.forEach(s=>s.on&&noAgg(s.on,false));if(where)noAgg(where,false);(group??[]).forEach(e=>noAgg(e,false));(items??[]).forEach(i=>noAgg(i.e,true));if(hav)noAgg(hav,true);ord.forEach(o=>noAgg(o.e,true));
 const cols=[];const al=new Set();for(const s of S){if(!tabs.has(s.t)||al.has(s.a))die('NAME');al.add(s.a);for(const c of tabs.get(s.t).cols)cols.push([s.a,c]);s.end=cols.length;}
 const find=(e,n)=>{const m=[];for(let i=0;i<n;i++)if(cols[i][1]===e.c&&(e.a===null||cols[i][0]===e.a))m.push(i);return m.length===1?m[0]:die('NAME');};
 const bind=(e,n)=>{if(e.t==='col')e.ix=find(e,n);e.k.forEach(x=>bind(x,n));};
 for(const s of S)if(s.on)bind(s.on,s.end);const A=cols.length;if(where)bind(where,A);(group??[]).forEach(e=>bind(e,A));
 const G=(group??[]).map(e=>e.key);
 if(!items)items=cols.map(([a,c],i)=>({e:{t:'col',k:[],a,c,ix:i,key:G.includes('i'+c)?'i'+c:['i'+a,'o.','i'+c].join('\u0001'),star:1},n:null}));
 items.forEach(i=>i.e.star||bind(i.e,A));if(hav)bind(hav,A);
 const names=items.map(i=>i.n??(i.e.t==='col'?i.e.c:null));
 const keys=ord.map(({e,d})=>{if(e.t==='lit'&&typeof e.v==='bigint'){if(e.v<1n||e.v>BigInt(items.length))die('NAME');return{i:Number(e.v)-1,d};}if(e.t==='col'&&e.a===null&&names.includes(e.c))return{i:names.indexOf(e.c),d};if(dist)die('NAME');bind(e,A);return{e,d};});
 const grouped=group!==null||items.some(i=>has(i.e))||(hav&&has(hav))||ord.some(o=>has(o.e));
 const gchk=e=>{if(G.includes(e.key)||e.t==='agg')return;if(e.t==='col')die('NAME');e.k.forEach(gchk);};
 if(grouped){items.forEach(i=>gchk(i.e));if(hav)gchk(hav);keys.forEach(k=>k.e&&gchk(k.e));}
 let worst=null;const note=k=>{if(worst===null||PR[k]<PR[worst])worst=k;};const safe=f=>{try{return f();}catch(x){if(!(x instanceof Er))throw x;note(x.k);return undefined;}};
 function ev(e,c){if(c.g){const i=G.indexOf(e.key);if(i>=0)return c.gv[i];}const E=i=>ev(e.k[i],c);
  switch(e.t){case'lit':return e.v;case'par':return E(0);case'col':return c.r[e.ix];
  case'neg':{const v=E(0);return v===null?null:typeof v==='string'?die('TYPE'):rng(-v);}
  case'ar':{const a=E(0),b=E(1);if(e.o!=='||'&&(typeof a==='string'||typeof b==='string'))die('TYPE');if(a===null||b===null)return null;switch(e.o){case'||':return `${a}${b}`;case'+':return rng(a+b);case'-':return rng(a-b);case'*':return rng(a*b);case'/':return b===0n?null:rng(a/b);default:return b===0n?null:a%b;}}
  case'cmp':{const a=E(0),b=E(1);return bi(cc(e.o,a,b));}case'isn':return bi((E(0)===null)!==e.n);case'not':return bi(NOT(truth(E(0))));
  case'and':{const a=E(0),b=E(1);return bi(AND(truth(a),truth(b)));}case'or':{const a=E(0),b=E(1);return bi(OR(truth(a),truth(b)));}
  case'in':{const v=e.k.map((_,i)=>E(i));const x=v[0],L=v.slice(1);let r=x!==null&&L.some(y=>cc('=',x,y)===true)?true:x===null||L.includes(null)?null:false;return bi(e.n?NOT(r):r);}
  case'btw':{const x=E(0),y=E(1),z=E(2);const r=AND(cc('>=',x,y),cc('<=',x,z));return bi(e.n?NOT(r):r);}
  case'like':{const a=E(0),b=E(1);if(a===null||b===null)return null;return bi(like(`${a}`,`${b}`)!==e.n);}
  case'case':for(let i=0;i<e.n;i++)if(truth(E(2*i))===true)return E(2*i+1);return e.el?E(2*e.n):null;
  case'fn':{if(e.f==='COALESCE'){for(let i=0;i<e.k.length;i++){const v=E(i);if(v!==null)return v;}return null;}const v=E(0);if(v===null)return null;if(e.f==='LENGTH')return BigInt([...`${v}`].length);if(e.f==='UPPER')return `${v}`.replace(/[a-z]/g,x=>x.toUpperCase());if(typeof v==='string')die('TYPE');return rng(v<0n?-v:v);}
  case'agg':{if(e.f==='*')return BigInt(c.g.length);let bad=null;const vs=[];for(const r of c.g){try{const v=ev(e.k[0],{r});if(v!==null)vs.push(v);}catch(x){if(!(x instanceof Er))throw x;if(bad===null||PR[x.k]<PR[bad])bad=x.k;}}if(bad)die(bad);
   if(e.f==='COUNT')return BigInt(e.d?new Set(vs.map(vk)).size:vs.length);if(e.f==='SUM'){if(vs.some(v=>typeof v==='string'))die('TYPE');return vs.length?rng(vs.reduce((a,b)=>a+b,0n)):null;}if(!vs.length)return null;return vs.reduce((a,b)=>(e.f==='MIN'?cmp(b,a)<0:cmp(b,a)>0)?b:a);}}}
 const tst=(e,c)=>safe(()=>truth(ev(e,c)))===true;
 let rows=tabs.get(S[0].t).rows;
 for(const s of S.slice(1)){const t=tabs.get(s.t),nr=[];for(const r of rows){let h=false;for(const x of t.rows){const w=[...r,...x];if(tst(s.on,{r:w})){nr.push(w);h=true;}}if(s.l&&!h)nr.push([...r,...t.cols.map(()=>null)]);}rows=nr;}
 if(where)rows=rows.filter(r=>tst(where,{r}));let ctx;
 if(grouped){const m=new Map();if(group===null)m.set('',{g:rows,gv:[]});else for(const r of rows){const gv=group.map(e=>safe(()=>ev(e,{r}))??null);const k=gv.map(vk).join('\u0002');if(!m.has(k))m.set(k,{g:[],gv});m.get(k).g.push(r);}ctx=[...m.values()];if(hav)ctx=ctx.filter(c=>tst(hav,c));}
 else{ctx=rows.map(r=>({r}));if(hav)ctx=ctx.filter(c=>tst(hav,c));}
 let out=ctx.map(c=>{const v=items.map(i=>safe(()=>ev(i.e,c)));return{v,k:keys.map(k=>k.e?safe(()=>ev(k.e,c)):v[k.i])};});
 if(worst)die('VALUE');
 if(dist){const seen=new Set();out=out.filter(o=>{const k=o.v.map(vk).join('\u0002');if(seen.has(k))return false;seen.add(k);return true;});}
 const kc=(a,b)=>a===null?(b===null?0:-1):b===null?1:cmp(a,b);
 out.sort((x,y)=>{for(let i=0;i<keys.length;i++){const d=kc(x.k[i],y.k[i]);if(d)return keys[i].d?-d:d;}return 0;});
 const a=off>1000000n?1000000:Number(off);out=out.slice(a,lim===null||lim>1000000n?undefined:a+Number(lim));
 return [...out.map(o=>o.v.map(v=>v===null?'NULL':`${v}`).join('|')),`(${out.length} rows)`].join('\n');}
const o=[];for(const line of fs.readFileSync(0,'utf8').split('\n')){if(!line.trim())continue;const w=/^ *(\w+)/.exec(line)[1].toUpperCase();
 if(w==='TABLE'){const t=lex(line);tabs.set(t[1][1],{cols:t.slice(3).filter(x=>x[0]==='i').map(x=>x[1]),rows:[]});}
 else if(w==='INSERT'){const t=lex(line);let row=null,neg=false;for(const [k,v] of t.slice(3)){if(k==='o'&&v==='(')row=[];else if(k==='o'&&v===')')tabs.get(t[1][1]).rows.push(row);else if(k==='o'&&v==='-')neg=true;else if(k==='n'){row.push(neg?-v:v);neg=false;}else if(k==='s')row.push(v);else if(v==='NULL')row.push(null);}}
 else try{o.push(run(line));}catch(e){if(!(e instanceof Er))throw e;o.push('ERROR '+e.k);}}
process.stdout.write(o.join('\n')+'\n');
