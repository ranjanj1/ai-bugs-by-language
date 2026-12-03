import fs from 'fs';
// integers only: interest is kept as a BigInt numerator over 10^8 * 360*365*366
const Y=360n*365n*366n,DEN=100000000n*Y;
const J=(y,m,d)=>Math.round(Date.UTC(y,m-1,d)/864e5);const D=s=>{const [y,m,d]=s.split('-').map(Number);return{y,m,d,j:J(y,m,d),s};};
const mk=(y,m,d)=>({y,m,d,j:J(y,m,d),s:`${y}-${String(m).padStart(2,'0')}-${String(d).padStart(2,'0')}`});
const fromJ=j=>{const t=new Date(j*864e5);return mk(t.getUTCFullYear(),t.getUTCMonth()+1,t.getUTCDate());};
const dim=(y,m)=>new Date(Date.UTC(y,m,0)).getUTCDate();const C=s=>BigInt(s.replace('.',''));
const rateI=s=>{const neg=s[0]==='-';const [a,b='']=s.replace('-','').split('.');const v=BigInt(a+b.padEnd(6,'0'));return neg?-v:v;};
const leap=y=>dim(y,2)===29;
function yf(b,p,q){if(b==='30/360'){const d1=p.d===31?30:p.d;const d2=q.d===31&&d1===30?30:q.d;return BigInt(360*(q.y-p.y)+30*(q.m-p.m)+d2-d1)*365n*366n;}
 if(b==='ACT/360')return BigInt(q.j-p.j)*365n*366n;if(b==='ACT/365')return BigInt(q.j-p.j)*360n*366n;
 let t=0n;for(let y=p.y;y<=q.y;y++){const a=Math.max(p.j,J(y,1,1)),e=Math.min(q.j,J(y+1,1,1));if(e>a)t+=BigInt(e-a)*360n*(leap(y)?365n:366n);}return t;}
const fm=v=>{const n=v<0n;const s=(n?-v:v).toString().padStart(3,'0');return(n?'-':'')+s.slice(0,-2)+'.'+s.slice(-2);};
const hu=(n,d)=>{const neg=n<0n;if(neg)n=-n;const r=(2n*n+d)/(2n*d);return neg?-r:r;};const min=(a,b)=>a<b?a:b;
function plan(h,O,out){const amt=C(h[2]),st=D(h[3]);const o={};const rates=[[st.j,rateI(h[4])]],ex=[];const rl=[];
 for(const f of O){if(f[0]==='RATE')rl.push([D(f[1]).j,rateI(f[2])]);else if(f[0]==='EXTRA')ex.push([D(f[1]).j,C(f[2])]);else o[f[0]]=f.slice(1);}
 rl.sort((a,b)=>a[0]-b[0]);rates.push(...rl);ex.sort((a,b)=>a[0]-b[0]);const rate=j=>{let r;for(const [d,v] of rates)if(d<=j)r=v;return r;};
 const n=+o.TERM[0],k=+(o.EVERY?.[0]??1),eom='EOM' in o&&st.d===dim(st.y,st.m),sk=new Set((o.SKIP??[]).map(Number)),fee=C(o.FEE?.[0]??'0.00'),up=o.ROUNDUP?C(o.ROUNDUP[0]):0n,stop=o.STOP?+o.STOP[0]:-1,[me,pp]=o.METHOD,p=pp?C(pp):0n;
 out.push(h[1]);let bal=amt,ti=0n,tt=0n,prev=st,lastd=st,x=0;
 for(let i=1;i<=n;i++){const t=st.y*12+st.m-1+i*k,y=Math.floor(t/12),m=t%12+1;const d=mk(y,m,eom?dim(y,m):Math.min(st.d,dim(y,m)));
  let acc=0n,a=prev;
  for(let j=prev.j;j<d.j;){while(x<ex.length&&ex[x][0]<=j){const q=min(ex[x++][1],bal);bal-=q;tt+=q;}
   let nx=d.j;for(const [e] of rl)if(e>j&&e<nx)nx=e;if(x<ex.length&&ex[x][0]<nx)nx=ex[x][0];
   const q=nx===d.j?d:fromJ(nx);acc+=bal*rate(j)*yf(h[5],a,q);a=q;j=nx;}
  const it=hu(acc,DEN);if(bal===0n&&it===0n)break;ti+=it;lastd=d;
  if(sk.has(i)&&i!==n&&i!==stop){bal+=it;out.push(`${i} ${d.s} ${fm(it)} SKIPPED ${fm(bal)}`);}
  else{let pr=me==='level'?min(p-it,bal):me==='equal'?min(hu(amt,BigInt(n)),bal):0n;if(i===n||i===stop)pr=bal;else if(up){const s=it+pr+fee;const c=((s%up)+up)%up;if(c)pr=min(bal,pr+up-c);}
   bal-=pr;const s=it+pr+fee;tt+=s;out.push(`${i} ${d.s} ${fm(it)} ${fm(pr)} ${fm(fee)} ${fm(s)} ${fm(bal)}`);}
  prev=d;}
 out.push(`TOTAL ${fm(ti)} ${fm(tt)} ${lastd.j-st.j}`);}
const out=[];let h,O;for(const l of fs.readFileSync(0,'utf8').split('\n')){const f=l.split(' ');if(!l)continue;if(f[0]==='LOAN'){h=f;O=[];}else if(f[0]==='END')plan(h,O,out);else O.push(f);}
console.log(out.join('\n'));
