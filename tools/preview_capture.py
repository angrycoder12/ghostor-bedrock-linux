#!/usr/bin/env python3
"""Launch only the disposable preview and capture its client rectangle."""
import json
from pathlib import Path
import subprocess
import time
import os
import sys
root=Path(__file__).resolve().parent.parent
recovery='--recovery' in sys.argv
suffix='-recovery' if recovery else ''
log=(root/f'docs/validation/preview{suffix}-runtime.log').open('w')
env=dict(os.environ)
if recovery:env['GHOSTOR_PREVIEW_RECOVERY']='1'
preview=subprocess.Popen([str(root/'ghostor'),'preview'],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT)
def dispatch(expression):
    result=subprocess.check_output(['hyprctl','dispatch',expression],text=True)
    log.write(result);log.flush()
    if 'error:' in result.lower():raise RuntimeError(result)
try:
    deadline=time.monotonic()+15
    while time.monotonic()<deadline:
        clients=json.loads(subprocess.check_output(['hyprctl','clients','-j']))
        candidates=[c for c in clients if c.get('title')=='Ghostor rendering preview']
        if candidates:
            client=candidates[-1]
            if recovery:
                finish=time.monotonic()+23
                previous=None
                while time.monotonic()<finish:
                    current=json.loads(subprocess.check_output(['hyprctl','clients','-j']))
                    host=next((c for c in current if c.get('title')=='Ghostor rendering preview' and c.get('mapped')),None)
                    address=host['address'] if host else None
                    if address and address!=previous:
                        dispatch('hl.dsp.focus({window='+json.dumps('address:'+address)+'})')
                        x,y=host['at'];w,h=host['size']
                        dispatch(f'hl.dsp.cursor.move({{x={x+w//2},y={y+h//2}}})')
                    previous=address
                    time.sleep(.15)
            else:
                time.sleep(6)
            clients=json.loads(subprocess.check_output(['hyprctl','clients','-j']))
            client=next(c for c in clients if c.get('title')=='Ghostor rendering preview')
            subprocess.run(['python3',str(root/'tools/x11_inspect.py')],stdout=log,stderr=subprocess.STDOUT,check=True)
            x,y=client['at'];width,height=client['size']
            target=root/f'docs/validation/rendering-preview{suffix}.png'
            subprocess.run(['grim','-g',f'{x},{y} {width}x{height}',str(target)],check=True)
            print(target)
            break
        time.sleep(.2)
    else:
        raise SystemExit('Preview window was not found.')
finally:
    # Let the preview exit itself so its renderer thread shuts down cleanly.
    preview.wait(timeout=90)
    log.close()
