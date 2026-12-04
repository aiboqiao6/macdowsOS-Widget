import bisect, csv, ctypes, json, os, re, sys
from pathlib import Path
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
HERE=Path(os.environ.get('MACDOWSOS_NOTIFICATION_RE_OUTPUT', str(Path(__file__).resolve().parents[2] / 'artifacts' / 'notification-re'))).resolve()
sys.path.insert(0,str(HERE/'python'))
import pefile, capstone
INVENTORY=json.loads((HERE/'inventory.json').read_text())
undecorator=ctypes.WinDLL('dbghelp').UnDecorateSymbolName
undecorator.argtypes=[ctypes.c_char_p,ctypes.c_char_p,ctypes.c_uint,ctypes.c_uint]
undecorator.restype=ctypes.c_uint

def undecorate(name):
    buffer=ctypes.create_string_buffer(65536)
    if undecorator(name.encode(),buffer,len(buffer),0): return buffer.value.decode(errors='replace')
    return name

def symbols(module):
    with (HERE/(module+'.symbols.tsv')).open(encoding='utf8',newline='') as stream:
        return sorted([(int(row['rva'],16),int(row['length']),undecorate(row['name']),row['name']) for row in csv.DictReader(stream,delimiter='\t')])

def disasm(module,pattern):
    record=next(item for item in INVENTORY if Path(item['path']).name.lower()==module.lower())
    pe=pefile.PE(record['path']); base=pe.OPTIONAL_HEADER.ImageBase
    sym=symbols(module); addresses=[item[0] for item in sym]
    imports={i.address-base:i.name.decode() if i.name else '#'+str(i.ordinal) for entry in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[]) for i in entry.imports}
    def describe(address):
        relative=address-base
        if relative in imports: return 'IAT '+imports[relative]
        idx=bisect.bisect_right(addresses,relative)-1
        if idx>=0 and 0<=relative-sym[idx][0]<max(sym[idx][1],1) and 'string' not in sym[idx][2]: return sym[idx][2] + ('+0x%x'%(relative-sym[idx][0]) if relative!=sym[idx][0] else '')
        if relative<0 or relative>=pe.OPTIONAL_HEADER.SizeOfImage: return ''
        try: blob=pe.get_data(relative,200)
        except pefile.PEFormatError: return ''
        if re.match(rb'(?:[\x20-\x7e]\0){5}',blob): return repr(blob.decode('utf-16le',errors='replace').split('\0')[0])
        if re.match(rb'[\x20-\x7e]{5}',blob): return repr(blob.split(b'\0')[0].decode(errors='replace'))
        return 'RVA 0x%x'%relative
    md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64);md.detail=True
    result=[]
    matched=[item for item in sym if re.search(pattern,item[2],re.I) or re.search(pattern,item[3],re.I)]
    for address,length,name,raw in matched:
        result.append('\n; RVA 0x%x size %d %s'%(address,length,name))
        if length==0 or length>16000: continue
        for ins in md.disasm(pe.get_data(address,length),base+address):
            annotations=[]
            for op in ins.operands:
                if op.type==capstone.x86.X86_OP_IMM and (ins.group(capstone.CS_GRP_CALL) or ins.group(capstone.CS_GRP_JUMP)):
                    annotations.append(describe(op.imm))
                elif op.type==capstone.x86.X86_OP_MEM and op.mem.base==capstone.x86.X86_REG_RIP:
                    annotations.append(describe(ins.address+ins.size+op.mem.disp))
            result.append('%08x  %-8s %-48s ; %s'%(ins.address-base,ins.mnemonic,ins.op_str,' | '.join(a for a in annotations if a)))
    return '\n'.join(result)

if __name__=='__main__':
    module=sys.argv[1]; pattern=sys.argv[2]
    if len(sys.argv)>3 and sys.argv[3]=='--list':
        for address,length,name,raw in symbols(module):
            if re.search(pattern,name,re.I): print('%08x %5d %s'%(address,length,name))
    else: print(disasm(module,pattern))
