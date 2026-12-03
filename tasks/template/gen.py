import sys,random;sys.path.insert(0,'../../tools');import genlib
DATA='''title = "A & <b> \\"q\\" 'x'"
n = 0
neg = -5
z = 00
t = true
f = false
e = ""
name = "outer"
list.0 = "one"
list.1 = 2
list.2 = ""
list.3 = true
objs.0.name = "o1"
objs.0.sub.0.v = "s1"
objs.0.sub.1.v = "s2"
objs.1.name = "o2"
objs.1.sub = []
objs.2.x = "noname"
m.b = 1
m.a = "two"
m.c.d = "deep"
m.c.name = "cn"
none = []
eo = {}
nest.0.0 = 1
nest.0.1 = 2
nest.1.0 = 3
multi = "l1\\nl2"
each = "EV"
tree.v = "r"
tree.kids.0.v = "k1"
tree.kids.0.kids.0.v = "k11"
tree.kids.0.kids.0.kids = []
tree.kids.1.v = "k2"
tree.kids.1.kids = []'''.split('\n')
P={'p1':['[{{name}}]'],'p2':['a','','  b {{> p1}} c','{{#list}}','- {{.}}','{{/list}}'],'p3':['  {{> p2}}','x'],'tree':['{{v}}','{{#kids}}','  {{> tree}}','{{/kids}}'],'bad':['{{#x}}'],'del':['{{=[ ]=}}','[name] {{name}}'],'multi':['{{multi}}','{{{multi}}}'],'empty':[]}
def T(main,ps=P,data=DATA):
    o=['=== data']+data
    for k,v in ps.items(): o+=['=== part '+k]+v
    return o+['=== main']+main
cs=[]
cs.append(T(['{{title}}|{{{title}}}|{{&title}}|{{& title }}|{{ title }}|{{n}}|{{neg}}|{{z}}|{{t}}|{{f}}|{{e}}|{{missing}}|{{list}}|{{m}}|{{nest}}|{{m.c.d}}|{{m.c.zz}}|{{list.1}}|{{list.9}}|{{list.01}}|{{title.x}}|{{.}}|{{@index}}','{{#n}}n{{/n}}{{^n}}N{{/n}}{{#z}}z{{/z}}{{^z}}Z{{/z}}{{#neg}}{{.}}{{/neg}}{{#t}}t{{.}}{{/t}}{{#f}}f{{/f}}{{#e}}e{{/e}}{{#none}}none{{/none}}{{^none}}NONE{{/none}}{{#eo}}eo{{/eo}}{{^eo}}EO{{/eo}}{{#title}}{{{.}}}{{/title}}','{{#if eo}}a{{else}}b{{/if}}{{#if none}}a{{else}}b{{/if}}{{#if m.c.d}}a{{else}}b{{/if}}{{#if missing}}a{{/if}}{{#if list}}{{.}}{{/if}}']))
cs.append(T(['{{#list}}{{@index}}{{@first}}{{@last}}{{@key}}={{.}};{{/list}}','{{#each m}}{{@key}}:{{.}}:{{name}}:{{@index}}:{{@last}};{{/each}}','{{#objs}}{{name}}({{#sub}}{{v}} {{name}} {{../name}} {{@index}}.{{../@index}} {{../../name}} {{../../../name}}|{{/sub}}{{^sub}}-{{../name}}{{/sub}}){{/objs}}','{{#nest}}[{{#.}}{{.}}{{^@last}},{{/@last}}{{/.}}]{{/nest}}','{{#each none}}x{{else}}{{name}}!{{/each}}{{#each title}}x{{else}}no{{/each}}{{#each eo}}x{{else}}eo{{/each}}{{#each missing}}x{{/each}}','{{#m}}{{name}} {{c.name}} {{#c}}{{name}} {{../a}} {{a}} {{../name}}{{/c}}{{/m}}','{{#each}}sec {{.}}{{/each}}{{#if}}x{{/if}}','{{#m.c}}{{d}}{{b}}{{m.b}}{{c.d}}{{/m.c}}','{{#list}}{{#if .}}{{@index}}{{else}}E{{@index}}{{/if}}{{#t}}{{@index}}{{../@index}}{{.}}{{/t}}{{/list}}','{{#each nest}}{{#each .}}{{@index}}{{../@index}}{{@key}}{{/each}}{{/each}}']))
cs.append(T(['a','  {{! c }}  ','b {{! c }}','{{!','multi','}}','c{{! x','y }}','  {{! q','r }} d','{{#t}}','in','{{/t}}','{{#t}} x','{{/t}} ','{{#t}}{{/t}}','  {{^f}}\t','y','{{else}}']))
cs.append(T(['{{#if t}}','yes','  {{else}}','no','{{/if}}','{{#if f}}','yes','{{else}}','no','{{/if}}','{{#list}}','  {{.}}','{{/list}}','{{#if t}}a{{else}}','b','{{/if}}c','','{{#f}}','gone','{{/f}}','','end']))
cs.append(T(['  {{> p2}}','{{> p2}}x','x{{> p1}}y','\t{{> p3}}','   {{> p3}}','{{>empty}}','  {{> nope}}  ','[{{> nope}}]','{{#objs}}',' {{> p1}}','{{/objs}}','{{#tree}}','{{> tree}}','{{/tree}}','  {{> multi}}','{{>del}}{{name}}','{{> del }}','{{#m}}{{>p1}}{{#c}}{{>p1}}{{/c}}{{/m}}']))
cs.append(T(['{{=<% %>=}}','<%name%> {{name}} <%& title%> <%{title}%>','<%={{ }}=%>','{{name}}','{{= | | =}}','|name| |#t|','|.|','|/t|','|={{ }}=|{{{title}}}','{{#t}}{{=[[ ]]=}}[[name]]{{name}}[[/t]][[name]]{{name}}','[[={{ }}=]]','{{name}}x{{=<< >>=}}','<<name>>']))
for m in (['{{name'],['{{{name}}'],['{{#t}}'],['{{/t}}'],['{{#t}}{{#f}}{{/t}}{{/f}}'],['{{#each list}}{{/list}}'],['{{#if t}}{{else}}{{else}}{{/if}}'],['{{else}}'],['{{#t}}{{else}}{{/t}}'],['{{}}'],['{{# }}{{/}}'],['{{> }}'],['{{!}}ok'],['{{#f}}{{> bad}}{{/f}}ok'],['x{{> bad}}'],['{{& }}'],['{{{ }}}'],['{{=a=}}'],['{{=a b}}'],['{{#each list}}{{#if .}}{{/each}}{{/if}}'],['{{^t}}{{else}}{{/t}}'],['{{#t}}{{/t }}ok'],['{{# t }}ok{{/ t}}'],['{{#each  list }}{{.}}{{/each}}'],['{{#if t}}{{/if t}}'],[]): cs.append(T(m,{'bad':P['bad']},DATA[:9]))
cs.append(T(['{{#tree}}{{> r}}{{/tree}}'],{'r':['{{#n}}','{{n}}','  {{> r}}','{{/n}}']},['tree.n.v = "0"']+['tree'+'.n'*(i+1)+'.v = "%d"'%i for i in range(150)]+['tree'+'.n'*151+' = []']))
cs.append(T(['{{#each big}}','{{#if @first}}','<','{{/if}}','{{x}}{{#../name}}!{{/../name}}{{#y}}{{z}}{{/y}}','{{#if @last}}',' >','{{else}}',' ,','{{/if}}','{{/each}}'],{},['name = "é<"']+['big.%d.%s = %s'%(i,k,v) for i in range(3000) for k,v in (('x','"v%d&"'%i),('y.z',str(i)))]))
def rnd(s):
    r=random.Random(s)
    names=['name','t','f','list','objs','sub','m','c','v','.','@index','@last','../name','../.','missing','none','m.c','objs.0.name','n','nest','../../name','@key','d','../@index']
    def blk(d):
        o=[]
        for _ in range(r.randint(1,4)):
            x=r.random();n=r.choice(names);ws=r.choice(['','','  ',' '])
            if x<.25: o.append(ws+'{{%s}}'%n+r.choice(['',' x']))
            elif x<.32: o.append(ws+'{{{%s}}}'%n)
            elif x<.4: o.append(ws+r.choice(['{{! hi }}','text','{{> p1}}','{{> p2}}','a{{> p3}}b','','{{> tree}}']))
            elif d>0:
                k=r.choice(['#','#','^','#each ','#if ']);c={'#':n,'^':n,'#each ':'each','#if ':'if'}[k]
                inner=blk(d-1)
                if 'a' in k or 'i' in k:
                    if r.random()<.5: inner=inner+['{{else}}']+blk(d-1)
                if r.random()<.3: o.append(ws+'{{%s%s}}'%(k,n)+' '.join(inner)+'{{/%s}}'%c)
                else: o+=[ws+'{{%s%s}}'%(k,n)]+inner+[r.choice(['',' '])+'{{/%s}}'%c+r.choice(['','','q'])]
            else: o.append('w')
        return o
    ps=dict(P); ps['tree']=['<{{name}}>']
    return T(blk(4)+blk(3),ps)
for s in range(1,16): cs.append(rnd(s))
genlib.write(cs)
