import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
def show(l): return l+['halt']
vals=['0','1','-1','0x7fffffff','0x80000000','5','-7','33','0xffff0000']
for ops in (['add','sub','adc','sbc'],['mul','mulh','and','or','xor'],['shl','shr','sar','ror'],['cmp','tst']):
    o=['.input 0']
    k=0
    for op in ops:
        for x in vals:
            for y in vals:
                o+=['mov r1, #%s'%x,'mov r2, #%s'%y]+(['mov r5,#%d'%(k%2),'shr r5,#1','mov r5,#%d'%(k%2*3),'shr r5,#1'] if op in('adc','sbc','shl','ror','shr','sar') else [])+['%s r1, r2'%op,'call sh']; k+=1
    o+=['halt','sh: outx r1','mov r4,#0','jnz a1','a1:','push r1','ret']
    # flag printer: print flags via jumps
    o=o[:-6]+['sh: jc c1','jmp c0','c1: mov r3,#1','jmp cz','c0: mov r3,#0','cz: outx r1','out r3','ret']
    cs.append(o)
o=['trap h']
k=0
for op in ('div','rem','udiv','urem'):
    for x in vals:
        for y in vals[:7]: o+=['mov r1,#%s'%x,'trap h','%s r1,#%s'%(op,y),'out r1']
o+=['halt','h: out r0','outu r1','add r1,#2','mov r2,r1','mov r1,#777','jmpr r2']
cs.append(o)
fl=['jz','jnz','jc','jnc','jn','jnn','jv','jnv','jlt','jge','jgt','jle','jb','jae','ja','jbe']
o=[]
n=0
for x in ('0','1','-1','0x7fffffff','0x80000000','5'):
    for y in ('0','1','-1','0x7fffffff','0x80000000','5'):
        o+=['mov r1,#%s'%x,'mov r6,#0']
        for j in fl:
            o+=['cmp r1,#%s'%y,'%s L%d'%(j,n),'jmp M%d'%n,'L%d: mov r6,r6'%n,'add r6,#1','M%d: add r6,r6'%n]; n+=1
        o+=['outx r6']
cs.append(show(o))
cs.append('''.const A B+1
.const B 1<<4|3 ^ 1 & 7
.const C -(-9223372036854775807-1)
.const D ~0 >> 1 ; keeps sign
.const E1 -7/2*2 + -7%3
.const F1 0xffffffffffffffff
.const Q ';'
.const R '"'
MiX: .WORD A, B, C, D, E1, F1, Q, R, end, lab, MiX, 1-2-3, 2+3*4<<1, 7&3|8^1, 0x80000000*2, 'A'+1
t: .text "q;\\"\\\\\\n;é😀" ; comment "x
.byte 255,256,-1,0x1ff
.org 200
x1: x2: .space 3+MiX
y: .byte 9
.org 4092
.word 0x01020304
lab: MOV R1 , #0
loop: LD r2,[r1 + MiX]
outx r2
add r1,#4
cmp r1,#64
jnz loop
mov r1,#t
l2: ldb r2,[r1]
cmp r2,#0
jz z
outc r2 ; prints bytes as code points
add r1,#1
jmp l2
z: mov r3,#x1
out r3
mov r3,#x2
out r3
mov r3,#y
out r3
ldbs r4,[y-1+0]
ldb r4,[y]
out r4
ld r5,[4092]
outx r5
ldbs r5,[sp - 1]
out r5
mov r1,#t+14
ldbs r5,[r1-0]
out r5
ldb r5,[r1 - 1]
out r5
lea r6,[r1 + -20]
out r6
lea r6,[SP-0xffffffff]
out r6
end: halt'''.split('\n'))
for body in ('ld r1,[4093]','st r1,[4093]','ldb r1,[4096]','ldb r1,[-1]','mov r1,#-4\nld r2,[r1+8]\nld r2,[r1]','pop r1','push #7\npop sp\nout sp\npop r1','mov sp,#3\npush #1','mov sp,#0\ncall 0','mov sp,#2\ncall 99','call 1','jmp 5','jmp 3\nnop','ret','push #100\nret','push #-1\nret','mov r1,#-1\njmpr r1','callr r2','trap 100\nudiv r1,#0','trap -1\nudiv r1,#0','trap 3\nudiv r1,#0\nnop\nout r0\nudiv r2,r3','trap 0\nld r5,[5000]\n','trap x\nnop\nx: nop','mov r1,#0xd800\noutc r1','mov r1,#0x10ffff\noutc r1\nadd r1,#1\noutc r1','mov r1,#65\noutc r1\nmov r1,#10\noutc r1\noutc r1\nhalt','mov r1,#233\noutc r1\nhalt','l: jmp l','','; nothing','a: b:','in r1\nout r1\nin r2\nout r2\n.input -1, 4294967295, -2147483648\nin r3\noutu r3\nin r4\njc e\nnop\ne: halt','push sp\npop r1\nout r1\nhalt','mov r7,#100\npush r7\npush #5\nld r1,[sp+4]\nout r1\nhalt','call f\nout r3\nhalt\nf: mov r3,#42\nst r3,[sp]\npush #2\npush #1\nret','neg r1\nmov r2,#0x80000000\nneg r2\noutx r2\nhalt','mov r1,#1\nmov r2,#0\nshl r1,r2\nshl r1,#32\nshl r1,#31\nshl r1,#1\nhalt','sub r1,#1\nmov r2,#5\nhalt','mov r1,#3\npop r1'):
    cs.append(body.split('\n'))
# recursion: fib + sieve
cs.append('''.org 0x400
sv: .space 500
mov r1,#2
o: mov r2,r1
mul r2,r2
cmp r2,#500
jae pr
ldb r3,[r1+sv]
tst r3,r3
jnz nx
i: mov r3,#1
stb r3,[r2+sv]
add r2,r1
cmp r2,#500
jb i
nx: add r1,#1
jmp o
pr: mov r1,#2
p2: ldb r3,[r1+sv]
tst r3,r3
jnz p3
out r1
p3: add r1,#1
cmp r1,#500
jlt p2
mov r1,#15
call fib
out r2
mov r1,#30
call fib
out r2
halt
fib: cmp r1,#2
jge rec
mov r2,r1
ret
rec: push r1
sub r1,#1
call fib
pop r1
push r2
sub r1,#2
call fib
pop r3
add r2,r3
ret'''.split('\n'))
def rnd(seed):
    r=random.Random(seed);n=r.choice([15,40,120]);o=['.input '+', '.join(str(r.choice([0,1,-1,-2147483648,4294967295,77])) for _ in range(6)),'d: .word 1, -2, 0x12345678, d, e, 0x80000000','.byte 1,2,3','e: .text "ab\\n"']
    R=lambda:'r%d'%r.randrange(7)
    S=lambda:r.choice([R(),R(),'#%s'%r.choice(['0','1','-1','31','0x7fffffff','0x80000000','d','e+4','7','40'])])
    Mm=lambda:r.choice(['[d]','[e]','[%s]'%R(),'[%s + 4]'%R(),'[sp-%d]'%r.randint(0,9),'[d+%d]'%r.randint(0,30),'[4090]'])
    for i in range(n):
        op=r.choice('mov mov add sub adc sbc mul mulh div rem udiv urem and or xor shl shr sar ror cmp tst not neg ld ld ldb ldbs st stb lea push pop in out outu outx jz jnz jc jnc jn jv jlt jge jgt jle jb ja jbe call trap'.split())
        l='L%d: '%i
        if op in('not','neg','pop','in','out','outu','outx'): l+=op+' '+R()
        elif op=='push': l+='push '+S()
        elif op in('ld','ldb','ldbs','st','stb','lea'): l+='%s %s, %s'%(op,R(),Mm())
        elif op[0]=='j' or op in('call','trap'): l+='%s L%d'%(op,min(n-1,i+r.randint(1,8)) if r.random()<.93 else r.randrange(n))
        else: l+='%s %s, %s'%(op,R(),S())
        o.append(l)
    return o+['halt']
for s in range(1,15): cs.append(rnd(s))
genlib.write([c if c else [''] for c in cs])
