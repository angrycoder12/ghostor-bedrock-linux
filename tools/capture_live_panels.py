import json,subprocess,time
from pathlib import Path
root=Path(__file__).resolve().parent.parent
out=root/'docs/validation'
end=time.monotonic()+90
captures=0
while time.monotonic()<end and captures<4:
    active=json.loads(subprocess.check_output(['hyprctl','activewindow','-j']))
    if active.get('class')=='minecraft.windows.exe':
        time.sleep(1)
        active=json.loads(subprocess.check_output(['hyprctl','activewindow','-j']))
        if active.get('class')!='minecraft.windows.exe':continue
        captures+=1
        (out/f'live-panel-state-{captures}.json').write_text(json.dumps(active,indent=2))
        result=subprocess.check_output(['python3',str(root/'tools/x11_inspect.py')],text=True)
        (out/f'live-panel-state-{captures}.log').write_text(result)
        x,y=active['at'];w,h=active['size']
        subprocess.run(['grim','-g',f'{x},{y} {w}x{h}',str(out/f'live-panels-{captures}.png')],check=True)
        print(f'Captured game panel state {captures}',flush=True)
        time.sleep(3)
    else:time.sleep(.2)
if not captures:raise SystemExit('Minecraft was not focused during capture window')
