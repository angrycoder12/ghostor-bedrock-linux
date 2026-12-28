import json,subprocess,time,sys
from pathlib import Path
root=Path(__file__).resolve().parent.parent
out=root/'docs/validation'
def query(name):return json.loads(subprocess.check_output(['hyprctl',name,'-j']))
def dispatch(expression):
    result=subprocess.check_output(['hyprctl','dispatch',expression],text=True)
    if 'error:' in result.lower():raise RuntimeError(result)
def focus(client):
    dispatch('hl.dsp.focus({window='+json.dumps('address:'+client['address'])+'})')
    x,y=client['at'];w,h=client['size']
    dispatch(f'hl.dsp.cursor.move({{x={x+w//2},y={y+h//2}}})')
previous=query('activewindow');cursor=query('cursorpos')
games=[c for c in query('clients') if c.get('class')=='minecraft.windows.exe' and c.get('title')=='Minecraft']
if len(games)!=1:raise SystemExit('Need exactly one game window')
game=games[0]
try:
    for i in range(1,4):
        focus(game);time.sleep(2)
        if i==1 and '--open' in sys.argv:
            if query('activewindow').get('address')!=game['address']:raise RuntimeError('Game focus was not acquired')
            dispatch('hl.dsp.send_key_state({mods="",key="Insert",state="down"})')
            time.sleep(.05)
            dispatch('hl.dsp.send_key_state({mods="",key="Insert",state="up"})')
            time.sleep(1)
        active=query('activewindow')
        (out/f'live-child-panel-state-{i}.json').write_text(json.dumps(active,indent=2))
        result=subprocess.check_output(['python3',str(root/'tools/x11_inspect.py')],text=True)
        (out/f'live-child-panel-state-{i}.log').write_text(result)
        if game.get('address'):
            game=next(c for c in query('clients') if c.get('title')=='Minecraft' and c.get('class')=='minecraft.windows.exe')
            x,y=game['at'];w,h=game['size']
            subprocess.run(['grim','-g',f'{x},{y} {w}x{h}',str(out/f'live-child-panels-{i}.png')],check=True)
        print('Captured transition',i,active.get('class'),flush=True)
        if previous.get('address') and previous['address']!=game['address']:
            focus(previous);time.sleep(2)
finally:
    if previous.get('address'):focus(previous)
    dispatch(f'hl.dsp.cursor.move({{x={cursor["x"]},y={cursor["y"]}}})')
