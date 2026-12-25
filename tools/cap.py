import socket, time, os, subprocess
from PIL import Image

def send(sock, cmd):
    sock.sendall((cmd + '\n').encode())
    time.sleep(0.4)
    try:
        sock.settimeout(0.3)
        sock.recv(4096)
    except:
        pass

iso='/mnt/d/METRO-OS/AG-0.05/metro-os.iso'
mon='/tmp/qmon2'
ppm='/tmp/shot.ppm'
try: os.unlink(mon)
except: pass
p=subprocess.Popen(['qemu-system-i386','-m','256M','-cdrom',iso,'-boot','d','-vga','std','-display','none','-monitor','unix:'+mon+',server,nowait'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(15)
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
s.connect(mon)
time.sleep(0.5)
try: s.recv(4096)
except: pass

def shot(name, wait=1):
    time.sleep(wait)
    try: os.unlink(ppm)
    except: pass
    send(s,'screendump ' + ppm)
    time.sleep(1)
    if os.path.exists(ppm):
        Image.open(ppm).save('/mnt/d/METRO-OS/AG-0.05/Screenshot/'+name)
        print('saved', name)
    else:
        print('missing', name)

shot('desktop.png', 2)
for k in ['tab','down','down','down','ret']:
    send(s,'sendkey '+k)
    time.sleep(0.4)
shot('settings.png', 2)
send(s,'sendkey down'); time.sleep(0.3)
send(s,'sendkey ret'); time.sleep(0.5)
shot('settings-resolution.png', 1)
send(s,'sendkey esc'); time.sleep(0.3)
send(s,'sendkey esc'); time.sleep(0.3)
send(s,'sendkey esc'); time.sleep(0.3)
for k in ['tab','down','ret']:
    send(s,'sendkey '+k); time.sleep(0.4)
shot('file-manager.png', 2)

send(s,'quit')
s.close()
try: p.wait(timeout=5)
except: p.kill()
