import os,subprocess,time,socket
SERIAL='/tmp/angelos-screen-serial.log'
MON='/tmp/angelos-monitor.sock'
for p in (SERIAL,MON):
    try: os.remove(p)
    except: pass
proc=subprocess.Popen(['qemu-system-i386','-vga','std','-display','none','-boot','d','-cdrom','metro-os.iso','-drive','file=angelos-hdd.img,format=raw,if=ide,index=0,media=disk','-m','128M','-serial','file:'+SERIAL,'-monitor','unix:%s,server,nowait'%MON], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
def wait_for(marker,timeout=120):
    s=time.time()
    while time.time()-s<timeout:
        try: t=open(SERIAL,'r',errors='replace').read()
        except: t=''
        if marker in t: return t
        time.sleep(0.5)
    try: return open(SERIAL,'r',errors='replace').read()
    except: return ''
# wait for boot
wait_for('[boot] ui_run',120)
time.sleep(2)
# connect monitor
so=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); so.settimeout(5); so.connect(MON)
time.sleep(0.3)
try:
    so.settimeout(0.2); so.recv(4096)
except: pass
so.sendall(b'sendkey ctrl-alt-delete\n')
time.sleep(3)
# wait for second boot
s=time.time()
while time.time()-s<60:
    try: t=open(SERIAL,'r',errors='replace').read()
    except: t=''
    if t.count('[boot] kernel_main start') >= 2:
        break
    time.sleep(1)
try: t=open(SERIAL,'r',errors='replace').read()
except: t=''
print('boots=', t.count('[boot] kernel_main start'))
# show lines around reboot
for i,line in enumerate(t.splitlines()):
    if 'kernel_main start' in line or 'acpi_init' in line or 'ui_run' in line:
        print(line)
proc.terminate()
try: proc.wait(timeout=5)
except: proc.kill()
