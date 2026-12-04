import json, os, struct, sys
from pathlib import Path
from disassemble import HERE,symbols,INVENTORY,pefile
module='NotificationController.dll'
record=next(x for x in INVENTORY if Path(x['path']).name==module)
pe=pefile.PE(record['path']); base=pe.OPTIONAL_HEADER.ImageBase
sym=symbols(module)
config=next(x for x in sym if 'c_settingConfigs' in x[2])
rows=[]
for index in range(13):
    pointer,default,flags=struct.unpack('<QII',pe.get_data(config[0]+index*16,16))
    text=pe.get_data(pointer-base,256).decode('utf-16le',errors='replace').split('\0')[0] if pointer else None
    rows.append(dict(index=index,registry_value=text,default=default,flags=flags))
(HERE/'global-settings-table.json').write_text(json.dumps(rows,indent=2),encoding='utf8')
print('Settings table RVA',hex(config[0]))
for row in rows: print(row)
