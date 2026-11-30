# Reference acquisition on the authorized Mac; no credentials in this script.
import os,tempfile,subprocess,time,json,base64,glob,Quartz
from PIL import Image,ImageDraw
folder=tempfile.mkdtemp(prefix='macdows-widget-reference-')
movie=os.path.join(folder,'resize.mp4')
log=open(os.path.join(folder,'capture.log'),'w')
process=None
changes=[]
small=False
restored=False
def click(x,y,right=False):
    down=Quartz.kCGEventRightMouseDown if right else Quartz.kCGEventLeftMouseDown
    up=Quartz.kCGEventRightMouseUp if right else Quartz.kCGEventLeftMouseUp
    button=Quartz.kCGMouseButtonRight if right else Quartz.kCGMouseButtonLeft
    for kind in (down,up):
        Quartz.CGEventPost(Quartz.kCGHIDEventTap,Quartz.CGEventCreateMouseEvent(None,kind,(x,y),button))
        time.sleep(.03)
def escape():
    for down in (True,False): Quartz.CGEventPost(Quartz.kCGHIDEventTap,Quartz.CGEventCreateKeyboardEvent(None,53,down))
try:
    click(470,310,True)
    time.sleep(.3)
    launch=time.monotonic()
    process=subprocess.Popen(['/opt/homebrew/bin/ffmpeg','-hide_banner','-loglevel','warning','-f','avfoundation','-capture_cursor','1','-framerate','60','-i','2:none','-vf','scale=1710:1112,crop=800:420:0:30','-t','5','-c:v','libx264','-preset','ultrafast','-pix_fmt','yuv420p','-stats_period','0.05','-progress','pipe:1',movie],stdout=subprocess.PIPE,stderr=log,text=True)
    ready=False
    for line in process.stdout:
        value=line.strip().partition('=')[2]
        if line.startswith('out_time_us=') and value.isdigit() and int(value)>0:
            ready=True
            break
        if time.monotonic()-launch>12: break
    if not ready: raise RuntimeError('recorder did not produce frames')
    first=time.monotonic()
    time.sleep(.25)
    click(510,350)
    small=True
    changes.append({'action':'select small','afterFirstProgressSeconds':time.monotonic()-first})
    time.sleep(1.15)
    click(470,310,True)
    time.sleep(.3)
    click(510,374)
    restored=True
    changes.append({'action':'restore medium','afterFirstProgressSeconds':time.monotonic()-first})
    process.communicate(timeout=15)
    if process.returncode: raise RuntimeError('recording failed')
    subprocess.run(['/opt/homebrew/bin/ffmpeg','-hide_banner','-loglevel','error','-i',movie,'-vf','crop=400:240:350:170,fps=10,scale=320:192',os.path.join(folder,'frame-%03d.png')],check=True,timeout=15)
    frames=sorted(glob.glob(os.path.join(folder,'frame-*.png')))
    sheet=Image.new('RGB',(1600,216*((len(frames)+4)//5)),(30,30,30))
    draw=ImageDraw.Draw(sheet)
    for i,name in enumerate(frames):
        x=(i%5)*320;y=(i//5)*216
        with Image.open(name) as frame: sheet.paste(frame,(x,y+24))
        draw.text((x+5,y+5),f'{i/10:.1f}s',fill='white')
    timeline=os.path.join(folder,'timeline.png');sheet.save(timeline)
    metadata={'region':[0,30,800,420],'fps':60,'durationSeconds':5,'inputEvents':changes,'note':'Inputs measured after first encoder progress; not exact video PTS. Medium battery widget resized small, then medium restored. Foreground and pointer restored.'}
    print(json.dumps({'files':{'widget-resize.mp4':base64.b64encode(open(movie,'rb').read()).decode(),'widget-resize-timeline.png':base64.b64encode(open(timeline,'rb').read()).decode()},'metadata':metadata}))
finally:
    if process and process.poll() is None: process.terminate();process.wait(timeout=5)
    escape()
    if small and not restored:
        click(470,310,True);time.sleep(.3);click(510,374);time.sleep(.5)
    subprocess.run(['/usr/bin/osascript','-e','tell application id "ru.keepcoder.Telegram" to activate'],capture_output=True,timeout=5)
    Quartz.CGWarpMouseCursorPosition((330.7421875,77.99609375))
    log.close()
    for name in os.listdir(folder): os.unlink(os.path.join(folder,name))
    os.rmdir(folder)
