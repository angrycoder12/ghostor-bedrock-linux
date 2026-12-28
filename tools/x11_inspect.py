#!/usr/bin/env python3
import ctypes as C
import json
X=C.CDLL('libX11.so.6');E=C.CDLL('libXext.so.6');W=C.c_ulong;I=C.c_int;U=C.c_uint;P=C.c_void_p
X.XOpenDisplay.argtypes=[C.c_char_p];X.XOpenDisplay.restype=P
X.XDefaultRootWindow.argtypes=[P];X.XDefaultRootWindow.restype=W
X.XQueryTree.argtypes=[P,W,C.POINTER(W),C.POINTER(W),C.POINTER(C.POINTER(W)),C.POINTER(U)]
X.XFetchName.argtypes=[P,W,C.POINTER(C.c_char_p)]
X.XGetGeometry.argtypes=[P,W,C.POINTER(W),C.POINTER(I),C.POINTER(I),C.POINTER(U),C.POINTER(U),C.POINTER(U),C.POINTER(U)]
X.XFree.argtypes=[P]
class Attributes(C.Structure):
 _fields_=[('x',I),('y',I),('width',I),('height',I),('border_width',I),('depth',I),('visual',P),('root',W),('c_class',I),('bit_gravity',I),('win_gravity',I),('backing_store',I),('backing_planes',W),('backing_pixel',W),('save_under',I),('colormap',W),('map_installed',I),('map_state',I),('all_event_masks',C.c_long),('your_event_mask',C.c_long),('do_not_propagate_mask',C.c_long),('override_redirect',I),('screen',P)]
X.XGetWindowAttributes.argtypes=[P,W,C.POINTER(Attributes)]
class Rect(C.Structure):_fields_=[('x',C.c_short),('y',C.c_short),('width',C.c_ushort),('height',C.c_ushort)]
E.XShapeGetRectangles.argtypes=[P,W,I,C.POINTER(I),C.POINTER(I)];E.XShapeGetRectangles.restype=C.POINTER(Rect)
display=X.XOpenDisplay(None)
if not display: raise SystemExit('No X11 display')
seen=set();queue=[X.XDefaultRootWindow(display)]
while queue:
 window=queue.pop()
 if window in seen:continue
 seen.add(window)
 name=C.c_char_p();title=''
 if X.XFetchName(display,window,C.byref(name)) and name:
  title=name.value.decode(errors='replace');X.XFree(name)
 if 'Ghostor' in title:
  root=W();x=I();y=I();width=U();height=U();border=U();depth=U()
  X.XGetGeometry(display,window,C.byref(root),C.byref(x),C.byref(y),C.byref(width),C.byref(height),C.byref(border),C.byref(depth))
  count=I();ordering=I();rects=E.XShapeGetRectangles(display,window,0,C.byref(count),C.byref(ordering))
  samples=[[rects[i].x,rects[i].y,rects[i].width,rects[i].height] for i in range(min(8,count.value))] if rects else []
  if rects:X.XFree(rects)
  attributes=Attributes();X.XGetWindowAttributes(display,window,C.byref(attributes))
  print(json.dumps(dict(mapped=attributes.map_state,override_redirect=attributes.override_redirect,window=hex(window),title=title,geometry=[x.value,y.value,width.value,height.value],depth=depth.value,shape_rectangles=count.value,sample=samples)))
 root=W();parent=W();children=C.POINTER(W)();count=U()
 if X.XQueryTree(display,window,C.byref(root),C.byref(parent),C.byref(children),C.byref(count)):
  queue.extend(children[i] for i in range(count.value))
  if children:X.XFree(children)
