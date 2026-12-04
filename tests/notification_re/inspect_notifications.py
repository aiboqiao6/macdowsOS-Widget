"""Read-only PE/PDB inspection of the local Windows notification stack."""
import concurrent.futures, csv, hashlib, json, os, re, struct, subprocess, sys, urllib.request, uuid
from pathlib import Path
HERE = Path(os.environ.get('MACDOWSOS_NOTIFICATION_RE_OUTPUT', str(Path(__file__).resolve().parents[2] / 'artifacts' / 'notification-re'))).resolve()
HERE.mkdir(parents=True, exist_ok=True)
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, str(HERE / 'python'))
import pefile
WINDIR = Path(os.environ['WINDIR'])
DIA = os.environ.get('MACDOWSOS_DIA_DLL', r'C:\Program Files\Microsoft Visual Studio\2022\Community\DIA SDK\bin\amd64\msdia140.dll')
FILES = [WINDIR/'System32'/n for n in ('wpnservice.dll','WpnUserService.dll','wpncore.dll','wpnapps.dll','wpnclient.dll','NotificationController.dll','Windows.Internal.ShellCommon.dll')]
FILES += [WINDIR/'SystemApps'/'ShellExperienceHost_cw5n1h2txyewy'/'Windows.UI.ActionCenter.dll']
def inspect(path):
    pe = pefile.PE(str(path))
    result = dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest(), image_base=hex(pe.OPTIONAL_HEADER.ImageBase), image_size=pe.OPTIONAL_HEADER.SizeOfImage, timestamp=pe.FILE_HEADER.TimeDateStamp)
    for debug in getattr(pe,'DIRECTORY_ENTRY_DEBUG',[]):
        if debug.struct.Type == 2:
            raw = pe.get_data(debug.struct.AddressOfRawData,debug.struct.SizeOfData)
            if raw[:4] == b'RSDS':
                guid = uuid.UUID(bytes_le=raw[4:20]); age = struct.unpack_from('<I',raw,20)[0]
                result['pdb'] = dict(name=raw[24:].split(b'\0')[0].decode('utf8').replace('\\','/').split('/')[-1],guid=str(guid),age=age,key=guid.hex.upper()+format(age,'X'))
    result['imports'] = {entry.dll.decode():[s.name.decode(errors='replace') if s.name else '#'+str(s.ordinal) for s in entry.imports] for entry in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[])}
    result['delay_imports'] = {entry.dll.decode():[s.name.decode(errors='replace') if s.name else '#'+str(s.ordinal) for s in entry.imports] for entry in getattr(pe,'DIRECTORY_ENTRY_DELAY_IMPORT',[])}
    if getattr(pe,'VS_FIXEDFILEINFO',[]):
        version=pe.VS_FIXEDFILEINFO[0]; result['file_version']='.'.join(map(str,(version.FileVersionMS>>16,version.FileVersionMS&65535,version.FileVersionLS>>16,version.FileVersionLS&65535)))
    result['exports'] = [dict(ordinal=s.ordinal,name=s.name.decode(errors='replace') if s.name else '#'+str(s.ordinal),rva=hex(s.address)) for s in getattr(getattr(pe,'DIRECTORY_ENTRY_EXPORT',None),'symbols',[])]
    blob = path.read_bytes()
    candidates = [s.decode('ascii', errors='replace') for s in re.findall(rb'[\x20-\x7e]{6,}',blob)]
    candidates += [s.decode('utf-16le',errors='replace') for s in re.findall(rb'(?:[\x20-\x7e]\x00){6,}',blob)]
    strings = sorted(set(s for s in candidates if re.search('notif|toast|banner|presenter|quiethour',s,re.I)))
    (HERE/(path.name+'.strings.txt')).write_text('\n'.join(strings),encoding='utf8')
    return result

def fetch(item):
    info = item['pdb']; target = HERE/'symbols'/info['name']/info['key']/info['name']; target.parent.mkdir(parents=True,exist_ok=True)
    url = 'https://msdl.microsoft.com/download/symbols/'+info['name']+'/'+info['key']+'/'+info['name']
    if not target.exists():
        try:
            with urllib.request.urlopen(url,timeout=40) as response: data=response.read()
            target.write_bytes(data)
        except Exception as e: return dict(module=Path(item['path']).name,error=str(e),url=url)
    output = HERE/(Path(item['path']).name+'.symbols.tsv')
    process = subprocess.run([str(HERE/'dump_symbols.exe'),DIA,str(target),str(output)],text=True,capture_output=True)
    return dict(module=Path(item['path']).name,pdb_bytes=target.stat().st_size,url=url,returncode=process.returncode,result=process.stdout.strip(),error=process.stderr.strip())
if __name__=='__main__':
    inventory = [inspect(path) for path in FILES if path.exists()]
    (HERE/'inventory.json').write_text(json.dumps(inventory,indent=2),encoding='utf8')
    for item in inventory: print(Path(item['path']).name,item.get('pdb'))
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        results = list(pool.map(fetch,[item for item in inventory if 'pdb' in item]))
    (HERE/'symbol-downloads.json').write_text(json.dumps(results,indent=2),encoding='utf8')
    for result in results: print(json.dumps(result))
    raise SystemExit(1 if any(item.get("error") or item.get("returncode", 0) for item in results) else 0)
