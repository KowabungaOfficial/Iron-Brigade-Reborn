# The ActionScript 1 compiler both menu builders use: Python syntax in, bytecode out (only what the scripts need).
import ast,struct
def S(s): return b'\0'+s.encode()+b'\0'
def op(c,d=b''): return bytes([c])+(struct.pack('<H',len(d))+d if c>=0x80 else b'')
push=lambda d: op(0x96,d)
class C:
    def __init__(s): s.loc=set()
    def const(s,v):
        if v is None: return push(b'\x02')
        if v is True or v is False: return push(b'\x05'+bytes([v]))
        if isinstance(v,int): return push(b'\x07'+struct.pack('<i',v))
        if isinstance(v,float): x=struct.pack('<d',v); return push(b'\x06'+x[4:]+x[:4])
        return push(S(v))
    def e(s,n):
        if isinstance(n,ast.Constant): return s.const(n.value)
        if isinstance(n,ast.Name): return push(S(n.id))+op(0x1C)
        if isinstance(n,ast.Attribute): return s.e(n.value)+push(S(n.attr))+op(0x4E)
        if isinstance(n,ast.Subscript): return s.e(n.value)+s.e(n.slice)+op(0x4E)
        if isinstance(n,ast.List): return b''.join(s.e(x) for x in reversed(n.elts))+s.const(len(n.elts))+op(0x42)
        if isinstance(n,ast.BinOp): return s.e(n.left)+s.e(n.right)+op({ast.Add:0x47,ast.Sub:0x0B,ast.Mult:0x0C,ast.Div:0x0D}[type(n.op)])
        if isinstance(n,ast.UnaryOp) and isinstance(n.op,ast.USub) and isinstance(n.operand,ast.Constant): return s.const(-n.operand.value)
        if isinstance(n,ast.UnaryOp) and isinstance(n.op,ast.Not): return s.e(n.operand)+op(0x12)
        if isinstance(n,ast.Compare): return s.e(n.left)+s.e(n.comparators[0])+op({ast.Eq:0x49,ast.Lt:0x48,ast.Gt:0x67}[type(n.ops[0])])
        if isinstance(n,ast.Call):
            a=b''.join(s.e(x) for x in reversed(n.args))+s.const(len(n.args))
            if isinstance(n.func,ast.Attribute): return a+s.e(n.func.value)+push(S(n.func.attr))+op(0x52)
            return a+push(S(n.func.id))+op(0x3D)
        raise SystemExit('expr '+ast.dump(n))
    def st(s,n,infn):
        if isinstance(n,ast.Assign):
            t=n.targets[0]
            if isinstance(t,ast.Attribute): return s.e(t.value)+push(S(t.attr))+s.e(n.value)+op(0x4F)
            return push(S(t.id))+s.e(n.value)+op(0x3C)
        if isinstance(n,ast.Expr): return s.e(n.value)+op(0x17)
        if isinstance(n,ast.Return): return s.e(n.value)+op(0x3E)
        if isinstance(n,ast.FunctionDef):
            b=s.body(n.body,True); h=b'\0'+struct.pack('<H',len(n.args.args))+b''.join(a.arg.encode()+b'\0' for a in n.args.args)+struct.pack('<H',len(b))
            return push(S(n.name))+op(0x9B,h)+b+op(0x3C)          # local variable = function
        if isinstance(n,ast.If):
            t=s.body(n.body,infn); f=s.body(n.orelse,infn) if n.orelse else b''
            if f: t+=op(0x99,struct.pack('<h',len(f)))
            return s.e(n.test)+op(0x12)+op(0x9D,struct.pack('<h',len(t)))+t+f
        raise SystemExit('stmt '+ast.dump(n))
    def body(s,b,infn): return b''.join(s.st(x,infn) for x in b)
def tag(c,d): return struct.pack('<H',c<<6|(63 if len(d)>62 else len(d)))+(struct.pack('<I',len(d)) if len(d)>62 else b'')+d
