import os, re, socket, subprocess, sys, time
ROOT = os.path.dirname(os.path.abspath(__file__))
if not os.path.exists(os.path.join(ROOT, 'metro-os.iso')):
    ROOT = os.path.dirname(ROOT)
MON = "/tmp/angelos-monitor.sock"
SERIAL = "/tmp/angelos-screen-serial.log"

def wait_for(marker, timeout):
    start = time.time()
    while time.time() - start < timeout:
        try:
            with open(SERIAL, "r", errors="replace") as f:
                t=f.read()
                if marker in t: return t
        except OSError:
            pass
        time.sleep(0.5)
    try:
        return open(SERIAL,'r',errors='replace').read()
    except:
        return ''

def monitor_socket():
    start=time.time()
    while time.time()-start<60:
        if os.path.exists(MON):
            try:
                sock=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
                sock.settimeout(10)
                sock.connect(MON)
                sock.settimeout(0.3)
                try:
                    while sock.recv(65536): pass
                except: pass
                return sock
            except OSError:
                pass
        time.sleep(0.5)
    raise SystemExit('no monitor socket')

def command(sock, text, settle=0.6):
    try:
        sock.settimeout(0.2)
        while True:
            try:
                if not sock.recv(65536): break
            except: break
    except: pass
    sock.settimeout(settle)
    sock.sendall((text+'\n').encode())
    data=b''
    while True:
        try:
            chunk=sock.recv(65536)
        except socket.timeout:
            break
        if not chunk: break
        data+=chunk
    return data.decode('latin-1', errors='replace')

def vga_bytes(sock):
    out = command(sock, 'xp /4000xb 0xb8000', settle=3.0)
    vals=[]
    for line in out.splitlines():
        if ':' not in line: continue
        payload=line.split(':',1)[1]
        vals.extend(int(tok,16) for tok in re.findall(r'0x[0-9a-fA-F]+', payload))
    return vals

def dump(sock,title):
    raw=vga_bytes(sock)
    print('===',title)
    for row in range(25):
        cells=[]
        for col in range(80):
            i=(row*80+col)*2
            ch=raw[i] if len(raw)>i+1 else 32
            attr=raw[i+1] if len(raw)>i+1 else 7
            cells.append(chr(ch) if 32<=ch<127 else ' ')
        line=''.join(cells).rstrip()
        if line.strip(): print('%2d %s'%(row,line))
    sys.stdout.flush()

for p in (MON,SERIAL):
    try: os.remove(p)
    except: pass

iso=os.path.join(ROOT,'metro-os.iso')
hdd=os.path.join(ROOT,'angelos-hdd.img')
proc=subprocess.Popen([
 'qemu-system-i386','-vga','std','-display','none','-boot','d',
 '-cdrom',iso,
 '-drive','file=%s,format=raw,if=ide,index=0,media=disk'%hdd,
 '-m','128M','-serial','file:'+SERIAL,'-monitor','unix:%s,server,nowait'%MON
], cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

try:
    t=wait_for('Choice (1/2):',120)
    if 'Choice (1/2):' not in t:
        print('NO CHOICE'); print(t[-1000:]); sys.exit(1)
    sock=monitor_socket(); time.sleep(1)
    command(sock,'sendkey 2'); time.sleep(1)   # FAT32
    command(sock,'sendkey y'); time.sleep(2)   # confirm
    t=wait_for('[boot] ui_run',300)
    print('UI_RUN' if '[boot] ui_run' in t else 'NO_UI_RUN')
    time.sleep(2)
    dump(sock,'desktop')

    # open Applications menu -> Files
    for key in ['tab','sleep','ret','sleep','down','sleep','ret','sleep']:
        if key=='sleep': time.sleep(1)
        else: command(sock,'sendkey '+key)
    time.sleep(3)
    dump(sock,'files')

    # open Settings from menu (back to desktop first)
    command(sock,'sendkey esc'); time.sleep(1)
    command(sock,'sendkey esc'); time.sleep(1)
    for key in ['tab','sleep','down','sleep','down','sleep','down','sleep','ret','sleep']:
        if key=='sleep': time.sleep(1)
        else: command(sock,'sendkey '+key)
    time.sleep(4)
    dump(sock,'settings')

    print('---SERIAL TAIL---')
    print(t[-1000:])
    command(sock,'quit')
finally:
    try: proc.wait(timeout=10)
    except:
        try: proc.kill()
        except: pass
