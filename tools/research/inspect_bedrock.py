"""Offline PE inspection helpers; no process access or mutation. Needs pefile/capstone."""
import bisect, os, struct, sys
import capstone, pefile
path=os.environ.get('GHOSTOR_RESEARCH_IMAGE',os.path.expanduser('~/.local/share/bedrock-on-linux/games/release/1.26.65.1/Minecraft.Windows.exe'))
p=pefile.PE(path,fast_load=True)
base=p.OPTIONAL_HEADER.ImageBase
text_section=next(s for s in p.sections if s.Name.rstrip(b'\0')==b'.text')
code=text_section.get_data();cr=text_section.VirtualAddress
pdata=next(s.get_data() for s in p.sections if s.Name.startswith(b'.pdata'))
funcs=[f for f in struct.iter_unpack('<III',pdata[:len(pdata)//12*12]) if f[0]]
starts=[f[0] for f in funcs]
dis=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64);dis.detail=True

def bounds(r):
 f=funcs[bisect.bisect_right(starts,r)-1]
 if not f[0]<=r<f[1]:raise ValueError(f'RVA {r:x} is not in a runtime function')
 return f[:2]
def dump(r,n=None):
 a,b=bounds(r) if n is None else (r,r+n)
 print('FUNCTION',hex(a),hex(b))
 for i in dis.disasm(p.get_data(a,b-a),a):print(f'{i.address:08X} {i.bytes.hex():32} {i.mnemonic} {i.op_str}')
def find(h):
 pat=bytes.fromhex(h);pos=0;out=[]
 while (pos:=code.find(pat,pos))>=0:out.append(pos+cr);pos+=1
 return out
def calls(r):
 pos=0;out=[]
 while (pos:=code.find(b'\xe8',pos))>=0:
  if pos+5<=len(code) and pos+cr+5+struct.unpack_from('<i',code,pos+1)[0]==r:out.append(pos+cr)
  pos+=1
 return out
if __name__=='__main__':
 for arg in sys.argv[1:]:dump(int(arg,16))
