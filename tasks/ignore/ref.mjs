import fs from 'fs';
const L=fs.readFileSync(0,'utf8').split('\n');const n=+L[0];
const esc=c=>'\\u{'+c.codePointAt(0).toString(16)+'}';
// compile each part to a RegExp (u flag), tokens taken over code points
function part(p){const a=[...p];const T=[];for(let i=0;i<a.length;){const c=a[i];
 if(c==='*'){T.push(null);while(a[i]==='*')i++;}
 else if(c==='?'){T.push(/^[^]$/u);i++;}
 else if(c==='\\'){if(i+1>=a.length)return null;T.push(new RegExp('^'+esc(a[i+1])+'$','u'));i+=2;}
 else if(c==='['){let j=i+1,neg=false;if(a[j]==='!'||a[j]==='^'){neg=true;j++;}const items=[];const st=j;
   for(;;j++){if(j>=a.length)return null;if(a[j]===']'&&j>st)break;if(a[j]==='\\'){j++;if(j>=a.length)return null;items.push({c:a[j],e:1});}else items.push({c:a[j],e:0});}
   let s='';for(let k=0;k<items.length;){if(k+2<items.length&&items[k+1].c==='-'&&!items[k+1].e){if(items[k].c.codePointAt(0)<=items[k+2].c.codePointAt(0))s+=esc(items[k].c)+'-'+esc(items[k+2].c);k+=3;}else{s+=esc(items[k].c);k++;}}
   T.push(new RegExp('^'+(neg?(s?`[^${s}]`:'[^]'):(s?`[${s}]`:'[]'))+'$','u'));i=j+1;}
 else{T.push(new RegExp('^'+esc(c)+'$','u'));i++;}}
 return {test(str){let S=new Set([0]);const cl=S=>{for(const j of S)if(T[j]===null)S.add(j+1);return S;};cl(S);for(const ch of str){const N=new Set();for(const j of S){if(j>=T.length)continue;if(T[j]===null)N.add(j);else if(T[j].test(ch))N.add(j+1);}S=cl(N);if(!S.size)return false;}return S.has(T.length);}};}
const pats=[];
for(let i=1;i<=n;i++){let l=L[i];if(/^ *$/.test(l)||l[0]==='#')continue;l=l.replace(/(\\ )? *$/,(m,g)=>g??'');let neg=false;if(l[0]==='!'){neg=true;l=l.slice(1);}if(!l)continue;let dir=false;if(l.endsWith('/')){dir=true;l=l.slice(0,-1);}if(!l)continue;
 const anch=l.includes('/');if(l[0]==='/')l=l.slice(1);const ps=l.split('/').map(x=>anch&&x==='**'?'**':part(x));pats.push({i,neg,dir,anch,ps,bad:ps.includes(null)});}
function match(r,parts,isdir){if(r.bad||(r.dir&&!isdir))return false;if(!r.anch)return r.ps[0].test(parts.at(-1));
 // forward set of reachable positions
 let S=new Set([0]);r.ps.forEach((x,i)=>{const T=new Set();for(const j of S){if(x==='**'){for(let k=j+(i===r.ps.length-1?1:0);k<=parts.length;k++)T.add(k);}else if(j<parts.length&&x.test(parts[j]))T.add(j+1);}S=T;});
 return S.has(parts.length);}
const memo=new Map();
function dec(parts,d){const k=parts.join('/')+(d?'/':'');if(!memo.has(k)){let r=null;for(let i=pats.length-1;i>=0;i--)if(match(pats[i],parts,d)){r=pats[i];break;}memo.set(k,r);}return memo.get(k);}
const out=[];for(const p of L.slice(n+1)){if(!p)continue;const d=p.endsWith('/');const ps=(d?p.slice(0,-1):p).split('/');let r=null;let done=false;
 for(let q=1;q<ps.length;q++){const x=dec(ps.slice(0,q),true);if(x&&!x.neg){out.push('I '+x.i);done=true;break;}}
 if(!done){r=dec(ps,d);out.push((r&&!r.neg?'I ':'K ')+(r?r.i:0));}}
console.log(out.join('\n'));
