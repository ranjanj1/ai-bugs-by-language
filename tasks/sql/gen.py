import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
BASE=["TABLE t (a, b, s)","INSERT t VALUES (1, 10, 'x'), (2, NULL, 'y'), (3, 30, NULL), (NULL, 40, 'X'), (5, -7, ''), (2, 9223372036854775807, 'é😀')","TABLE u (a, c)","insert u values (1,'one'),(2,'two'),(2,'zwei'),(NULL,'none'),(7,'sev''en'),(1,'ONE')","TABLE e (q, r)"]
S=lambda *l: BASE+['SELECT '+x if not x.upper().startswith('SELECT') else x for x in l]
cs.append(S('* FROM t','a FROM t WHERE b','a FROM t WHERE s','a+b FROM t','a+1 FROM t','a/2, -7/2, -7%2, 7%-2, a/0, a%0 FROM t','9223372036854775807+1 FROM t','-9223372036854775807-1 FROM e','(-9223372036854775807-1)/-1 FROM u','(-9223372036854775807-1)%-1 FROM u LIMIT 1','9223372036854775808 FROM t','ABS(-9223372036854775807-1) FROM t','s||a||b FROM t',"s+1 FROM t WHERE a=3","s+1 FROM t WHERE a=1","NULL+s FROM t","b+s FROM t WHERE a=2",'LENGTH(s), UPPER(s), LENGTH(b), UPPER(-a) FROM t','ABS(s) FROM t','COALESCE(b,s,1/0) , COALESCE(NULL) FROM t','COALESCE(a, s+1) FROM t','COALESCE(b, s+1) FROM t','CASE WHEN a=1 THEN s WHEN a=2 THEN b ELSE \'z\' END FROM t','CASE WHEN a THEN 1 END FROM t','CASE WHEN s THEN 1 END FROM t','CASE WHEN a>0 THEN 1 ELSE s+1 END FROM t','CASE END FROM t','CASE ELSE 1 END FROM t'))
cs.append(S('a FROM t WHERE NOT b','a FROM t WHERE b IS NULL','a FROM t WHERE b IS NOT NULL AND a IS NULL','a FROM t WHERE a=NULL','a FROM t WHERE a<>2','a FROM t WHERE NOT a=2','NULL AND 0, NULL AND 1, NULL OR 1, NULL OR 0, NOT NULL, 5 AND 3, 0 OR 7 FROM u LIMIT 1',"0 AND 'x' FROM u","1 OR 's' FROM u","NULL AND s FROM t",'a IN (1,2), a IN (1,NULL), a NOT IN (1,NULL), a NOT IN (3), NULL IN (1), a IN (b,a) FROM t','b BETWEEN 10 AND 30, b NOT BETWEEN NULL AND 5, b BETWEEN 40 AND NULL, b BETWEEN NULL AND 5 FROM t',"s LIKE 'x', s LIKE '%', s LIKE '_', s NOT LIKE '_%', b LIKE '%0', s LIKE '__', s LIKE '' FROM t","c LIKE '%''%', c LIKE '%n%e', c LIKE 'o%n%_' FROM u","1 < 'a', 'a' < 1, 1 = '1', 'a' <> 1, 99 > '' , 'B'<'a' FROM u LIMIT 1","a FROM t WHERE a < s","a=1=1 FROM t",'a FROM t WHERE a BETWEEN 1 AND 2 AND b IS NOT NULL','a FROM t WHERE NOT a IN (1) AND NOT s LIKE \'y\'','- - a, -(-a), 1 - -1 FROM t','1+2||3*2 FROM u LIMIT 1',"a IS NULL IS NULL FROM t",'NOT a IS NULL FROM t','NOT NOT a FROM t','a + NOT b FROM t',"'a''b' FROM u LIMIT 1","'a FROM u",'a NOT = 1 FROM t','a FROM t WHERE (a=1)=1'))
cs.append(S('t.a, c FROM t JOIN u ON t.a=u.a','t.a, c FROM t LEFT JOIN u ON t.a=u.a','a FROM t JOIN u ON t.a=u.a','* FROM u AS x JOIN u AS y ON x.a=y.a AND x.c<y.c','* FROM u JOIN u ON 1','* FROM t LEFT JOIN e ON 1','* FROM e LEFT JOIN t ON 1','t.a, u.c, v.c FROM t LEFT JOIN u ON t.a=u.a AND u.c LIKE \'%o%\' LEFT JOIN u AS v ON v.a=u.a ORDER BY 1,2,3','x.a FROM t AS x JOIN u ON x.a=y.a JOIN u AS y ON 1','t.a FROM t AS x','x.s FROM t AS x LEFT JOIN u ON x.a=u.a WHERE u.a IS NULL','q FROM e','zz FROM t','a FROM zz','t.zz FROM t','u.a FROM t','a FROM t AS a JOIN u AS a ON 1','s FROM t JOIN u ON s','s FROM t JOIN u ON b','c FROM t LEFT JOIN u ON t.a=u.a AND t.b > 9 ORDER BY t.s DESC, c','1 FROM t LEFT u ON 1','1 FROM t JOIN u','COUNT(*) FROM t JOIN u ON t.a<u.a JOIN e ON 1','COUNT(*), COUNT(u.a), COUNT(DISTINCT u.a) FROM t LEFT JOIN u ON t.a < u.a','case from t','a from t where A=1','T.a from t','a fRoM t Where a>=3 oRdEr bY a dEsC'))
cs.append(S('a, COUNT(*), SUM(b), MIN(s), MAX(s) FROM t GROUP BY a','COUNT(*), SUM(q), MIN(q), COUNT(q) FROM e','q, COUNT(*) FROM e GROUP BY q','a FROM t GROUP BY b','a+1, a+1+1 FROM t GROUP BY a+1','a + 1 FROM t GROUP BY a+1','a+1 FROM t GROUP BY a','(a) FROM t GROUP BY a','a FROM t GROUP BY (a)','t.a FROM t GROUP BY a','a FROM t GROUP BY t.a','SUM(b) FROM t','SUM(b) FROM t WHERE b<100','SUM(b)+0 FROM t WHERE a=2','SUM(s) FROM t','SUM(s) FROM t WHERE s IS NULL','SUM(s+1), SUM(b)+1 FROM t','MIN(a+b) FROM t','COUNT(DISTINCT a), COUNT(DISTINCT s), COUNT(a) FROM t','COUNT(COUNT(a)) FROM t','a FROM t WHERE COUNT(*)>1','a FROM t GROUP BY COUNT(*)','SUM(a, b) FROM t','SUM(*) FROM t','SUM(DISTINCT a) FROM t','a, COUNT(*) AS n FROM t GROUP BY a HAVING COUNT(*)>1','a, COUNT(*) AS n FROM t GROUP BY a HAVING n>1','a FROM t GROUP BY a HAVING MIN(b) IS NULL','a FROM t HAVING a>1','COUNT(*) FROM t HAVING COUNT(*)>100','1 FROM e HAVING COUNT(*)=0','1 FROM t GROUP BY a HAVING s = 1','* FROM u GROUP BY a, c','* FROM u GROUP BY a','a FROM t GROUP BY a ORDER BY SUM(b)','a FROM t GROUP BY a ORDER BY COUNT(*) DESC, a','a, b FROM t ORDER BY COUNT(*)','b/10*10, COUNT(*) FROM t GROUP BY b/10*10 ORDER BY 1','CASE WHEN a>2 THEN 1 END, COUNT(*) FROM t GROUP BY CASE WHEN a>2 THEN 1 END','MAX(c), MIN(u.a) FROM u','MAX(s) FROM t GROUP BY a IS NULL','a FROM t GROUP BY a ORDER BY b','UPPER(s), COUNT(*) FROM t GROUP BY UPPER(s)','s FROM t GROUP BY s+1',"MIN(CASE WHEN a=1 THEN 'q' ELSE a END) , MAX(CASE WHEN a=1 THEN 'q' ELSE a END) FROM t"))
cs.append(S('DISTINCT a FROM t','DISTINCT a FROM u ORDER BY a DESC','DISTINCT a FROM u ORDER BY c','DISTINCT a, c FROM u ORDER BY c, a','DISTINCT a+0 FROM u ORDER BY a+0','DISTINCT a FROM u ORDER BY u.a','DISTINCT NULL FROM t','DISTINCT a AS c FROM u ORDER BY c','a AS c, c AS a FROM u ORDER BY a, c','a AS c FROM u ORDER BY c||\'\'','a FROM t ORDER BY 2','a FROM t ORDER BY 0','a FROM t ORDER BY -1','a FROM t ORDER BY 1+0','a FROM t ORDER BY b','a FROM t ORDER BY b DESC','s FROM t ORDER BY s','s FROM t ORDER BY s DESC LIMIT 2','a, s FROM t ORDER BY a DESC, s','a FROM t LIMIT 2 OFFSET 1','a FROM t LIMIT 0','a FROM t LIMIT 99 OFFSET 99','a FROM t LIMIT','a FROM t LIMIT -1','a FROM t OFFSET 1','a FROM t LIMIT 1 2','a a FROM t','a, FROM t','* , a FROM t','FROM t','a FROM','a FROM t ORDER a','a FROM t GROUP a','a FROM t WHERE','a FROM t JOIN','a FROM t)','(a FROM t','a FROM t; ','a.b.c FROM t','COALESCE() FROM t','LENGTH(a,b) FROM t','foo(a) FROM t','a FROM t ORDER BY a, b DESC, s ASC','a AS x, b AS x FROM t ORDER BY x','t.a, b FROM t ORDER BY a','zz, s+1 FROM t',' s+1, 9223372036854775807+a FROM t','9223372036854775807+a FROM t ORDER BY s+1','9223372036854775807+a FROM t WHERE a=0','CASE WHEN b>100 THEN b+b ELSE 1 END FROM t','a FROM t WHERE b+b>0 AND a=1','SUM(b)-1 FROM u JOIN t ON 1','a IN () FROM t','a IN (1 FROM t','COUNT(DISTINCT *) FROM t','t.* FROM t','select a from t','DISTINCT DISTINCT a FROM t','a FROM t AS','a FROM t t','NULL IS NULL, NULL IS NOT NULL FROM e','\'\' IS NULL FROM u LIMIT 1',"'|' , ' ' FROM u LIMIT 1"))
def rnd(seed):
    r=random.Random(seed);o=[]
    for t,cols in (('p',['a','b','s']),('q',['a','c','d']),('w',['k','v'])):
        o.append('TABLE %s (%s)'%(t,', '.join(cols)))
        o.append('INSERT %s VALUES %s'%(t,', '.join('('+', '.join(r.choice(['NULL',str(r.randint(-3,5)),str(r.randint(0,20)),"'%s'"%r.choice(['a','b','A','ab','é','','zz'])] if c in'sd' else ['NULL',str(r.randint(-3,5)),str(r.randint(0,9))]) for c in cols)+')' for _ in range(r.randint(3,14)))))
    def ex(cols,d,ag=False):
        x=r.random()
        if d<=0 or x<.35: return r.choice(cols) if r.random()<.65 else r.choice(['1','2','0','NULL',"'a'",'5'])
        if x<.55: return ex(cols,d-1,ag)+' '+r.choice(['+','-','*','/','%','||','+'])+' '+ex(cols,d-1,ag)
        if x<.62: return '('+ex(cols,d-1,ag)+')'
        if x<.67: return '-'+ex(cols,0)
        if x<.8: return r.choice(['COALESCE(%s, %s)'%(ex(cols,d-1),ex(cols,d-1)),'LENGTH(%s)'%ex(cols,d-1),'UPPER(%s)'%ex(cols,d-1),'ABS(%s)'%ex(cols,d-1)])
        if x<.9: return 'CASE WHEN %s THEN %s ELSE %s END'%(cond(cols,1),ex(cols,d-1),ex(cols,d-1))
        if ag: return r.choice(['COUNT(*)','COUNT(%s)','SUM(%s)','MIN(%s)','MAX(%s)','COUNT(DISTINCT %s)']).replace('%s',ex(cols,1))
        return r.choice(cols)
    def cond(cols,d):
        x=r.random()
        if d>0 and x<.3: return '(%s %s %s)'%(cond(cols,d-1),r.choice(['AND','OR']),cond(cols,d-1))
        if d>0 and x<.38: return 'NOT '+cond(cols,d-1)
        a=ex(cols,1)
        return r.choice(['%s %s %s'%(a,r.choice(['=','<>','<','<=','>','>=']),ex(cols,1)),a+r.choice([' IS NULL',' IS NOT NULL']),'%s %sIN (%s, %s)'%(a,r.choice(['','NOT ']),ex(cols,0),ex(cols,0)),'%s %sBETWEEN %s AND %s'%(a,r.choice(['','NOT ']),ex(cols,0),ex(cols,0)),"%s %sLIKE '%s'"%(a,r.choice(['','NOT ']),r.choice(['a%','%b','_','%','1%']))])
    for _ in range(45):
        k=r.choice([1,1,2,3]); cols=['p.a','p.b','b','s'] if k==1 else ['p.a','b','s','q.a','c','d']
        if k==1: cols.append('a')
        f='p'
        if k>1: f+=r.choice([' JOIN',' LEFT JOIN'])+' q ON '+r.choice(['p.a = q.a','p.a < q.a','p.s = q.d','p.b = q.c AND q.d IS NOT NULL'])
        if k>2: f+=r.choice([' JOIN',' LEFT JOIN'])+' w ON '+r.choice(['k = p.a','v = q.a','w.k = c']); cols+=['k','w.v']
        g=r.random()<.35
        if g:
            G=[r.choice(cols) for _ in range(r.choice([1,1,2]))]
            it=G+[ex(cols,1,True) if r.random()<.2 else r.choice(['COUNT(*)','SUM(%s)'%r.choice(['b','p.a']),'MIN(s)','MAX(b)','COUNT(DISTINCT s)']) for _ in range(2)]
            q='SELECT '+', '.join(it)+' FROM '+f
            if r.random()<.5: q+=' WHERE '+cond(cols,1)
            q+=' GROUP BY '+', '.join(G)
            if r.random()<.3: q+=' HAVING COUNT(*) %s %d'%(r.choice('<>'),r.randint(1,3))
            if r.random()<.7: q+=' ORDER BY '+', '.join(r.choice(['1','2','COUNT(*)',G[0]])+r.choice(['',' DESC']) for _ in range(2))
        else:
            it=[ex(cols,2)+(' AS n%d'%i if r.random()<.2 else '') for i in range(r.randint(1,3))]
            q='SELECT '+r.choice(['','','DISTINCT '])+r.choice([', '.join(it)]*4+['*'])+' FROM '+f
            if r.random()<.6: q+=' WHERE '+cond(cols,2)
            if r.random()<.6: q+=' ORDER BY '+', '.join(r.choice(['1',r.choice(cols),ex(cols,1)])+r.choice(['',' DESC',' ASC']) for _ in range(r.choice([1,2])))
            if r.random()<.2: q+=' LIMIT %d OFFSET %d'%(r.randint(0,5),r.randint(0,2))
        o.append(q)
    return o
for s in range(1,13): cs.append(rnd(s))
r=random.Random(77)
big=['TABLE b (i, g, n)','INSERT b VALUES '+', '.join('(%d, %d, %s)'%(i,r.randint(0,20),r.choice(['NULL',str(r.randint(0,99))])) for i in range(240)),'SELECT COUNT(*), SUM(x.n*y.n) FROM b AS x JOIN b AS y ON x.g=y.g','SELECT x.g, COUNT(*), MAX(x.n-y.n) FROM b AS x LEFT JOIN b AS y ON x.i<y.i AND x.n>y.n GROUP BY x.g ORDER BY 3 DESC, 1','SELECT DISTINCT x.n FROM b AS x JOIN b AS y ON x.n=y.i ORDER BY 1 LIMIT 5']
cs.append(big)
genlib.write(cs)
