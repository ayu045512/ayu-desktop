
from pathlib import Path
import hashlib,base64,io,re,math
from PIL import Image, ImageDraw
root=Path('native-rebuild')
assets=root/'ui/assets'
def digest(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def write_asset(name,im,**kwargs):
 p=assets/name
 previous=digest(p)
 size=Image.open(p).size
 assert im.size==size,(name,im.size,size)
 im.save(p,**kwargs)
 print('REPLACE',name,previous,'->',digest(p))
# These are deliberately abstract program UI placeholder graphics, not copies of photographs,
# proprietary brand graphics, album covers or character images.
def panel(w,h,a,b,kind):
 im=Image.new('RGB',(w,h))
 px=im.load()
 for y in range(h):
  for x in range(w):
   xf=x/max(1,w-1);yf=y/max(1,h-1)
   v=.30*xf+.48*yf+.18*math.sin((xf*.72+yf*.41)*math.pi)+.04*(math.sin(xf*15+yf*4)**2)
   v=min(1,max(0,v))
   px[x,y]=tuple(round(a[c]*(1-v)+b[c]*v) for c in range(3))
 d=ImageDraw.Draw(im)
 # Distinct original abstract banding for the dark UI texture and other previews.
 if kind=='texture':
  for y in range(0,h,8):
   d.line((0,y,w,y),fill=(21,23,27),width=1)
 else:
  for i,col in enumerate([a,b,tuple((x+y)//2 for x,y in zip(a,b))]):
   y=round(h*(.64+i*.13)); height=round(h*.24)
   d.polygon(((0,y),(int(w*.28),y-height),(int(w*.68),y+height//3),(w,y-height//2),(w,h),(0,h)),fill=col)
 return im
def source_size(name):
 with Image.open(assets/name) as im: return im.size
for name,a,b,kind in [
 ('black-texture.webp',(15,16,19),(28,30,35),'texture'),
 ('music/forest.webp',(16,33,44),(46,87,82),'abstract'),
 ('island-preview/forest.jpg',(16,35,49),(41,85,77),'abstract'),
 ('moments/cover.jpg',(27,44,70),(111,78,86),'abstract')]:
 w,h=source_size(name); img=panel(w,h,a,b,kind)
 write_asset(name,img,quality=92)
# Placeholder album artwork: an abstract record on a two-color panel.
def record_art(w,h):
 im=panel(w,h,(22,32,53),(88,59,107),'abstract')
 d=ImageDraw.Draw(im)
 r=min(w,h)*.35;cx=w/2;cy=h/2
 d.ellipse((cx-r,cy-r,cx+r,cy+r),fill=(19,24,31))
 d.ellipse((cx-r*.62,cy-r*.62,cx+r*.62,cy+r*.62),outline=(128,142,171),width=max(1,int(r*.06)))
 d.ellipse((cx-r*.23,cy-r*.23,cx+r*.23,cy+r*.23),fill=(141,163,206))
 return im
w,h=source_size('island-preview/cover.png')
write_asset('island-preview/cover.png',record_art(w,h),optimize=True)
# Music style card is a UI affordance; generate schematic examples with no old photo pixels.
for name in ['island-styles/music.png','island-styles/music-en.png']:
 w,h=source_size(name); im=Image.new('RGBA',(w,h),(0,0,0,0))
 d=ImageDraw.Draw(im)
 d.rounded_rectangle((2,2,w-3,h-3),radius=29,fill=(34,38,47,248))
 art=record_art(75,75).convert('RGBA'); im.alpha_composite(art,(17,18))
 d.rounded_rectangle((108,31,w-28,44),radius=6,fill=(225,232,239,255))
 d.rounded_rectangle((108,53,w-58,60),radius=4,fill=(145,156,168,255))
 d.rounded_rectangle((108,78,w-25,82),radius=2,fill=(73,84,97,255))
 d.rounded_rectangle((108,78,183,82),radius=2,fill=(172,191,209,255))
 d.ellipse((w//2-18,108,w//2+18,144),fill=(238,241,246,255))
 d.polygon(((w//2-5,118),(w//2+10,126),(w//2-5,134)),fill=(34,38,47,255))
 for x,back in [(w//2-62,True),(w//2+62,False)]:
  if back:
   d.polygon(((x+5,116),(x-6,126),(x+5,136)),fill=(193,206,220,255)); d.rectangle((x-10,117,x-8,135),fill=(193,206,220,255))
  else:
   d.polygon(((x-5,116),(x+6,126),(x-5,136)),fill=(193,206,220,255)); d.rectangle((x+8,117,x+10,135),fill=(193,206,220,255))
 write_asset(name,im,optimize=True)
# Simple neutral chat icons with different colors; labels remain QQ/WeChat only to identify
# notification sources. No proprietary logos or program resources redistributed here.
def chat_icon(w,h,color,two):
 scale=4; im=Image.new('RGBA',(w*scale,h*scale),(0,0,0,0))
 d=ImageDraw.Draw(im);w*=scale;h*=scale
 def bubble(x,y,bw,bh,fill,shadow=False):
  d.rounded_rectangle((x,y,x+bw,y+bh),radius=int(bh*.25),fill=fill)
  d.polygon(((x+int(bw*.22),y+bh-int(bh*.12)),(x+int(bw*.18),y+bh+int(bh*.17)),(x+int(bw*.43),y+bh-int(bh*.07))),fill=fill)
  if not shadow:
   for j in range(3):
    r=int(bh*.048); cx=x+int(bw*(.28+.22*j));cy=y+int(bh*.49)
    d.ellipse((cx-r,cy-r,cx+r,cy+r),fill=(255,255,255,255))
 if two:
  bubble(int(w*.26),int(h*.25),int(w*.60),int(h*.48),(42,130,114,220),True)
  bubble(int(w*.12),int(h*.14),int(w*.57),int(h*.47),(*color,255))
 else: bubble(int(w*.14),int(h*.19),int(w*.72),int(h*.60),(*color,255))
 return im.resize((w//scale,h//scale),Image.Resampling.LANCZOS)
for name,col,two in [('notifications/qq.png',(67,130,204),False),('notifications/wechat.png',(48,167,145),True)]:
 w,h=source_size(name); write_asset(name,chat_icon(w,h,col,two),optimize=True)
# Account badges are no longer exposed in Ayu's production manager. Keep an original
# neutral local placeholder for development compatibility and its source/hash.
badge=Image.new('RGBA',(192,192),(0,0,0,0));d=ImageDraw.Draw(badge)
d.rounded_rectangle((12,28,180,164),radius=44,fill=(49,73,119,255))
d.polygon([(96,50),(111,84),(148,87),(120,114),(124,148),(96,129),(68,148),(72,114),(44,87),(81,84)],fill=(236,224,169,255))
badge=badge.resize((48,48),Image.Resampling.LANCZOS)
f=io.BytesIO();badge.save(f,'WEBP',lossless=True);raw=f.getvalue()
p=root/'ui/account.js';t=p.read_text(encoding='utf8')
t=re.sub(r'// (?:原版 shared/lume-titlebar/assets/vip-badge.webp.*|Original neutral Ayu development badge; no upstream image embedded\.)\nexport const VIP_BADGE_URL=[^\n]*', '// Original neutral Ayu development badge; no upstream image embedded.\nexport const VIP_BADGE_URL=\'data:image/webp;base64,'+base64.b64encode(raw).decode('ascii')+'\';',t,count=1)
assert hashlib.sha256(raw).hexdigest()
p.write_text(t,encoding='utf8',newline='\n')
print('BADGE', hashlib.sha256(raw).hexdigest())
