import sys,random;sys.path.insert(0,'../../tools');import genlib
S='­';cs=[]
W=['a','to','the','quick','brown','extraordinary','ex'+S+'tra'+S+'or'+S+'di'+S+'nary','日本','日本語テキスト','été','😀','👨‍👩','x'*30,'中'*12,S+'lead','trail'+S,S,'a'+S+'b'+S+'c','no break','가나다','ｆｕｌｌ','​','à́'*9,'co'+S+'op'+S+'er'+S+'a'+S+'tion','中'+S+'文'+S+'字'+S+'符','..','...dots','-','z️','x'*7+S+'y'*40]
def rnd(seed):
    r=random.Random(seed);o=[]
    for _ in range(r.choice([6,20,60])):
        x=r.random()
        if x<.1: o.append('.width %d'%r.choice([5,6,8,11,20,33,80]))
        elif x<.2: o.append('.align '+r.choice(['left','right','center','justify','justify']))
        elif x<.28: 
            o.append('.indent %d %d'%r.choice([(0,0),(2,0),(0,3),(4,4),(1,2)]))
        elif x<.34: o+=['.pre']+[r.choice(['\ta\tb','中文\tx','  .width 3','.break','','é́'*30,'日'*41,'\t\t\t\t\t\t\tend',' '.join(r.choice(W) for _ in range(9))]) for _ in range(r.randint(0,4))]+(['.end'] if r.random()<.9 else ['.end '])
        elif x<.42: o+=['']*r.randint(1,3)
        elif x<.45: o.append(r.choice(['.break','.wat','.align middle','.width','.breaks','. x',' \t ','.pre x']))
        else: o.append(r.choice([' ','','','\t'])+r.choice([' ','  ','\t']).join(r.choice(W) for _ in range(r.randint(1,14)))+r.choice(['',' ']))
    return [x if not x.startswith('..') else 'q'+x for x in o]
for s in range(1,18): cs.append(rnd(s))
cs.append(['.width 5','.indent 4 4','中中中','a','ab','x'+S+'y','.indent 4 0','hello world','.indent 0 4','日a日','éé','.align right','ab cd','.align center','a','ab','.width 6','a b','','','.break','','text','','.pre'])
cs.append(['.width 10','.align justify','aa bb cc dd ee ff gg hh ii jj kk ll mm nn oo','a b c d e f g h i j k l m n','','one','two three four','.break','five six seven eight','.width 200',' '.join(['word']*900)])
cs.append(['.width 24','.align justify']+[' '.join(['lorem','ip'+S+'sum','dolor','sit','a'+S+'met','con'+S+'sec'+S+'te'+S+'tur'][(i*j)%6] for j in range(9)) for i in range(4000)])
genlib.write(cs)
