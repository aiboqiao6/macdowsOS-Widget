import bisect, json, os, struct, sys
from pathlib import Path
from disassemble import HERE,symbols,INVENTORY,pefile
sys.stdout.reconfigure(encoding='utf-8',errors='replace')
module='NotificationController.dll'; record=next(x for x in INVENTORY if Path(x['path']).name==module)
pe=pefile.PE(record['path']); base=pe.OPTIONAL_HEADER.ImageBase; sym=symbols(module)
tables=[]
for address,length,name,_ in sym:
    if 'vftable' not in name: continue
    if not (('MainControllerImpl' in name and ('for '+chr(96)+'INotificationController' in name)) or ('NotificationSettingsImpl' in name and ('for '+chr(96)+'INotificationSettings\'' in name))): continue
    rows=[]
    for slot in range(length//8):
        pointer=struct.unpack('<Q',pe.get_data(address+slot*8,8))[0]; rva=pointer-base
        aliases=[x[2] for x in sym if x[0]==rva]
        preferred=[x for x in aliases if ('MainControllerImpl::' in x if 'MainControllerImpl' in name else 'NotificationSettingsImpl::' in x)]
        rows.append(dict(slot=slot,rva=hex(rva),function=preferred[0] if preferred else (aliases[0] if aliases else '?'),aliases=aliases))
    tables.append(dict(name=name,rva=hex(address),slots=rows))
(HERE/'controller-vtables.json').write_text(json.dumps(tables,indent=2),encoding='utf8')
for table in tables:
    print(table['name'],'RVA',table['rva'])
    for row in table['slots']: print(row['slot'],row['rva'],row['function'][:240])
