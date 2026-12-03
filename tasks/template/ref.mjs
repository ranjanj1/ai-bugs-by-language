import fs from 'fs';
class Bad extends Error{}
const L=fs.readFileSync(0,'utf8').split('\n');if(L.at(-1)==='')L.pop();
const root=new Map();const parts=new Map();let main='';
{let mode=null,buf=[];const fl=()=>{const t=buf.map(x=>x+'\n').join('');if(mode==='main')main=t;else if(mode?.startsWith('part '))parts.set(mode.slice(5),t);};
for(const l of L){if(l.startsWith('=== ')){fl();mode=l.slice(4);buf=[];}else{buf.push(l);if(mode==='data'&&l.trim()){const i=l.indexOf(' = ');put(l.slice(0,i).split('.'),val(l.slice(i+3)));}}}fl();}
function val(s){if(s==='true')return true;if(s==='false')return false;if(s==='[]')return[];if(s==='{}')return new Map();if(s[0]==='"')return{t:s.slice(1,-1).replace(/\\(.)/g,(m,c)=>c==='n'?'\n':c)};return{n:s};}
function put(p,v){let c=root;p.forEach((n,i)=>{const last=i===p.length-1;const mk=()=>last?v:/^\d+$/.test(p[i+1])?[]:new Map();if(Array.isArray(c)){n=+n;if(last||n>=c.length)c[n]=mk();c=c[n];}else{if(last||!c.has(n))c.set(n,mk());c=c.get(n);}});}
const tr=s=>s.replace(/^[ \t\n]+|[ \t\n]+$/g,'');const esc=s=>s.replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
// recursive-descent: positions in the text, returns nodes
function parse(t){let i=0,o='{{',c='}}';const pend=[];
 function next(){const j=t.indexOf(o,i);if(j<0){const x=t.slice(i);i=t.length;return{k:'end',pre:x};}
  let s,b,e;if(o==='{{'&&c==='}}'&&t[j+2]==='{'){e=t.indexOf('}}}',j+3);if(e<0)throw new Bad();s='&';b=tr(t.slice(j+3,e));e+=3;}
  else{e=t.indexOf(c,j+o.length);if(e<0)throw new Bad();b=tr(t.slice(j+o.length,e));e+=c.length;
   if('#^/!>&'.includes(b[0])&&b){s=b[0];b=tr(b.slice(1));}else if(b[0]==='='){const m=/^=\s*(\S+)\s+(\S+?)\s*=$/.exec(b);if(!m)throw new Bad();o=m[1];c=m[2];s='=';}else if(b==='else')s='else';else s='v';}
  if(s!=='!'&&b==='')throw new Bad();let pre=t.slice(i,j),ind='',st=false;
  if(s!=='v'&&s!=='&'){const ls=t.lastIndexOf('\n',j-1)+1;const a=j===0?'':t.slice(ls,j);const ne=t.indexOf('\n',e);if(/^[ \t]*$/.test(a)&&ne>=0&&/^[ \t]*$/.test(t.slice(e,ne))){st=true;ind=a;pre=pre.slice(0,pre.length-a.length);e=ne+1;}}
  i=e;return{k:s,b,pre,ind};}
 function block(open){const main=[],alt=[];let cur=main,hasElse=false;
  for(;;){const x=next();if(x.pre)cur.push({k:'x',b:x.pre});
   if(x.k==='end'){if(open)throw new Bad();return{main,alt:null};}
   if(x.k==='/'){if(!open||x.b!==(open.close))throw new Bad();return{main,alt:hasElse?alt:null};}
   if(x.k==='else'){if(!open||!open.e||hasElse)throw new Bad();hasElse=true;cur=alt;continue;}
   if(x.k==='#'||x.k==='^'){const m=x.k==='#'?/^(each|if)\s+([^]+)$/.exec(x.b):null;const n=m?{k:m[1],b:m[2].split(/\s+/).join(' ')}:{k:x.k,b:x.b};Object.assign(n,block({close:m?m[1]:x.b,e:!!m}));cur.push(n);continue;}
   if(x.k==='!'||x.k==='=')continue;cur.push(x);}}
 return block(null).main;}
const M=undefined;
function look(n,ctx){while(n.startsWith('../')){n=n.slice(3);ctx=ctx?.up;if(!ctx)return M;}
 if(n==='.')return ctx.v;if(n[0]==='@'){for(let c=ctx;c;c=c.up)if(c.lp)return c.lp[n];return M;}
 const p=n.split('.');for(let c=ctx;c;c=c.up){if(c.v instanceof Map&&c.v.has(p[0])){let v=c.v.get(p[0]);for(const q of p.slice(1)){if(v instanceof Map&&v.has(q))v=v.get(q);else if(Array.isArray(v)&&/^(0|[1-9]\d*)$/.test(q)&&+q<v.length)v=v[+q];else return M;}return v;}}return M;}
const empty=v=>v===M||v===false||(Array.isArray(v)&&!v.length)||v?.t===''||(v?.n!==undefined&&/^-?0+$/.test(v.n));
const show=v=>v===M?'':v===true?'true':v===false?'false':Array.isArray(v)?v.map(show).join(','):v instanceof Map?'[object]':v.t??v.n;
const lp=(i,n,k)=>({'@index':{n:String(i)},'@first':i===0,'@last':i===n-1,'@key':k===undefined?{n:String(i)}:{t:k}});
const memo=new Map();function part(b,ind){const key=ind+'\0'+b;if(!memo.has(key)){let t=parts.get(b)??'';if(ind)t=t.replace(/^(?=[^\n])/gm,()=>ind);memo.set(key,parse(t));}return memo.get(key);}
let out=[];function run(ns,ctx){for(const n of ns)switch(n.k){case'x':out.push(n.b);break;case'v':out.push(esc(show(look(n.b,ctx))));break;case'&':out.push(show(look(n.b,ctx)));break;case'>':run(part(n.b,n.ind),ctx);break;
 default:{const v=look(n.b,ctx);const go=(x,l)=>run(n.main,{v:x,lp:l,up:ctx});if(n.k==='if'){if(!empty(v))run(n.main,ctx);else if(n.alt)run(n.alt,ctx);}else if(n.k==='^'){if(empty(v))run(n.main,ctx);}
  else if(Array.isArray(v)&&v.length)v.forEach((x,i)=>go(x,lp(i,v.length)));else if(n.k==='each'){if(v instanceof Map&&v.size)[...v].forEach(([k,x],i)=>go(x,lp(i,v.size,k)));else if(n.alt)run(n.alt,ctx);}
  else if(!empty(v))go(v,null);}}}
try{run(parse(main),{v:root,lp:null,up:null});process.stdout.write(out.join(''));}catch(e){if(!(e instanceof Bad))throw e;console.log('ERROR');}
