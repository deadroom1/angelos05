import os,subprocess,time
SERIAL='/tmp/angelos-screen-serial.log'
try: os.remove(SERIAL)
except: pass
proc=subprocess.Popen(['qemu-system-i386','-vga','std','-display','none','-boot','d','-cdrom','metro-os.iso','-drive','file=angelos-hdd.img,format=raw,if=ide,index=0,media=disk','-m','128M','-serial','file:'+SERIAL,'-monitor','none','-device','adlib'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for i in range(90):
    try: t=open(SERIAL,'r',errors='replace').read()
    except: t=''
    if '[boot] ui_run' in t: break
    time.sleep(1)
proc.terminate()
try: proc.wait(timeout=5)
except: proc.kill()
for line in open(SERIAL,'r',errors='replace').read().splitlines():
    if 'adlib' in line.lower() or 'sound' in line.lower() or 'boot] ui_run' in line:
        print(line)
