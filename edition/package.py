"""Ayu Desktop packaging. Use Python 3.10+ from the source root after Build.cmd."""
from pathlib import Path
import argparse,hashlib,os,zipfile,sys,subprocess,re,tempfile,shutil,stat
here=Path(__file__).resolve().parent
root=here.parent
parser=argparse.ArgumentParser(description='Package the exact Ayu 1.0.1 build')
parser.add_argument('output',nargs='?',default=str(root/'build-artifacts/output'))
mode=parser.add_mutually_exclusive_group(required=True)
mode.add_argument('--unsigned-test',action='store_true',help='local/CI test only; not a signed release')
mode.add_argument('--sign',action='store_true',help='trusted certificate + prepared signed taskbar required')
args=parser.parse_args()
source=root/'native-rebuild'
version='1.0.1'
product=f'Ayu-Desktop-{version}'
assert f'AssemblyVersion("{version}")' in (here/'Setup.cs').read_text(encoding='utf8')
bin=Path(os.environ.get('AYU_RELEASE_DIR', root/'build-artifacts/hf13')).resolve()
# Fail early if a nonmatching compiler locale silently lost header tracking.
# Mixing Organizer structure layouts across old/new objects can crash startup.
cache=(bin/'CMakeCache.txt').read_text(encoding='utf8')
ninja=re.search(r'^CMAKE_MAKE_PROGRAM:FILEPATH=(.+)$',cache,re.M)
if not ninja: raise RuntimeError('Ninja tool is missing from this build')
for obj,header in (
 ('CMakeFiles/lume-organizer-view.dir/platform/windows/organizer/organizer_motion.cpp.obj','organizer_view.h'),
 ('CMakeFiles/lume-organizer-session.dir/apps/shell/organizer_session.cpp.obj','organizer_model.h'),
 ('CMakeFiles/lume-dock-runtime.dir/platform/windows/dock/launchpad_window.cpp.obj','dock_model.h'),
):
 deps=subprocess.check_output([ninja[1],'-C',str(bin),'-t','deps',obj],text=True,encoding='utf8',errors='replace')
 if '(VALID)' not in deps or header not in deps:
  raise RuntimeError('Unsafe incremental build: no tracked include for '+obj+'; use a clean build from UTF-8 console')
work=root/'build-artifacts/qingyu'
work.mkdir(parents=True,exist_ok=True)
obj=Path(tempfile.mkdtemp(prefix='package-',dir=work))
out=Path(args.output).resolve()
out.mkdir(parents=True,exist_ok=True)
if any((out/name).exists() for name in (f'{product}-x64-Setup.exe',f'{product}-source.zip',f'{product}-SHA256.txt')):
 raise RuntimeError('Use a fresh output directory; existing release files will not be overwritten')
def signing(phase,path):
 if args.sign:
  subprocess.run(['pwsh','-NoProfile','-NonInteractive','-File',str(here/'sign_release.ps1'),'-Phase',phase,'-Path',str(path)],check=True)
if args.sign:
 signed=re.search(r'^LUME_SIGNED_TASKBAR_SOURCE:PATH=(.+)$',cache,re.M)
 if not signed: raise RuntimeError('Prepare and build with signed taskbar source before signing installer')
 signing('VerifyTaskbar',bin/'taskbar-runtime')
else:
 print('UNSIGNED TEST BUILD: not a digitally signed public release',flush=True)

csc=Path(os.environ['WINDIR'])/'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
files={}
windows_names=set()
forbidden_parts={'data','user-data','profiles','.ayu-history','ayudesktoparchive','ayushortcutbackups','ayu-clean-profile.v1'}
def personal_payload(name):
 parts=name.casefold().split('/')
 filename=parts[-1]
 if forbidden_parts.intersection(parts) or any(p.startswith(('ayubackup-','stage-')) for p in parts) or filename.endswith(('.lnk','.url','.json.bak','.json.tmp','.json.corrupt')):return True
 if not filename.endswith('.json'):return False
 if name.casefold()=='taskbar-runtime/settings.json':return False
 return (filename in {'settings.json','preferences.json','profile.json','config.json'} or
         re.search(r'(organizer|dock|application|desktop.icons|launchpad).*(preferences|settings|profile|state|config)',filename) is not None)
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def ordinary_path(path):
 # Reject any symlink/junction/reparse-point ancestor before packaging.
 # Path.resolve alone would hide a link's existence.
 candidate=path.absolute()
 for part in (candidate,*candidate.parents):
  attrs=part.lstat().st_file_attributes
  if attrs & stat.FILE_ATTRIBUTE_REPARSE_POINT: return False
 return True
def source_allowed(path):
 relative=path.relative_to(root)
 if any(part.lower() in {'__pycache__','.git','.vs','node_modules','test-results','data','build-artifacts','user-data','profiles','verification','playwright-report','coverage','.cache'} for part in relative.parts):
  return False
 name=path.name.casefold()
 if name in {'.env','.env.local','id_rsa','id_ed25519','credentials.json'} or name.startswith('.env.') or name.endswith(('.pfx','.p12','.snk','.key','.pem','.log','.lnk','.url','.dmp')):
  raise RuntimeError('Unexpected sensitive/development source path; review before release: '+relative.as_posix())
 if not ordinary_path(path): raise RuntimeError('Source crosses a reparse point: '+relative.as_posix())
 return True
def add(path,name=None):
 name=name or path.name
 if name.casefold() in windows_names or not path.is_file() or not ordinary_path(path) or '..' in name.split('/') or name.startswith('/') or ':' in name or '\\' in name or personal_payload(name):raise ValueError('Invalid or personal payload path: '+name)
 windows_names.add(name.casefold())
 files[name]=path
def tree(where,prefix):
 for f in sorted(where.rglob('*')):
  if f.is_file():add(f,prefix+'/'+f.relative_to(where).as_posix())
def compile_dotnet(dest,manifest,uninstall=False):
 flags=['/nologo','/target:winexe','/platform:x64','/optimize+','/codepage:65001','/win32icon:'+str(source/'packaging/ayu.ico'),'/out:'+str(dest),
  '/r:Microsoft.CSharp.dll','/r:System.IO.Compression.dll','/r:System.IO.Compression.FileSystem.dll','/resource:'+str(manifest)+',Files']
 flags.append('/resource:'+str(obj/'retired.txt')+',RetiredFiles')
 if uninstall:flags.append('/define:UNINSTALL')
 else:
  flags.append('/resource:'+str(obj/'payload.zip')+',Payload')
 subprocess.run([str(csc),*flags,str(here/'Setup.cs')],check=True)
retired={}
# These normal-production features are disabled. Their source and developer
# build targets are retained, but their binaries are not installed.
for file in """LumeMinimizeHost32.exe LumeMinimizeHost64.exe LumeMinimizeHook32.dll LumeMinimizeHook64.dll
LumeMinimize.NOTICE.md LumeMinimize.SOURCES.md""".split():
 f=bin/file
 if f.is_file(): retired[file]=sha(f)
for file in """AyuShell.exe AyuIconHost.exe AyuLauncher.exe AyuCanvasRenderer.exe AyuGlass.dll AyuGlass.NOTICE
WebView2Loader.dll WebView2-LICENSE.txt WebView2-NOTICE.txt""".split():
 f=bin/file
 if args.sign and file in ('AyuShell.exe','AyuIconHost.exe','AyuLauncher.exe','AyuCanvasRenderer.exe','AyuGlass.dll'):
  copy=obj/file;shutil.copyfile(f,copy);signing('SignFile',copy);f=copy
 add(f)
tree(bin/'taskbar-runtime','taskbar-runtime')
tree(source/'packaging/notification-identity/Assets','Assets')
tree(source/'licenses','licenses')
add(source/'music-runtime/vendor/folia/LICENSE','licenses/music-online/Folia-LICENSE.txt')
add(source/'music-runtime/vendor/SOURCES.md','licenses/music-online/SOURCES.md')
add(source/'platform/windows/widget_ui/LICENSE','WidgetUI-LICENSE.txt')
add(source/'platform/windows/widget_ui/SOURCES.md','WidgetUI-SOURCES.md')
add(root/'LICENSE','LICENSE.txt')
add(root/'THIRD-PARTY.md')
add(root/'AYU.md')
for doc in ('CHANGELOG.md','SOURCE-REVISION.txt','PRIVACY.md','SECURITY.md'):
 if (root/doc).is_file(): add(root/doc)
if (root/'docs/USER-GUIDE.md').is_file(): add(root/'docs/USER-GUIDE.md','USER-GUIDE.md')
stamp=(obj/'ui-integrity.stamp')
stamp.write_bytes(b"ayu UI integrity boundary\r\n")
add(stamp)
manifest=(bin/'generated/ui_integrity_manifest.h').read_text(encoding='utf8')
ui=re.findall(r'\{L"([^"]+)", (\d+)ULL, "([a-f0-9]{64})"\}',manifest)
assert len(ui)>200 and len(ui)==len((bin/'ui/payload-manifest.txt').read_text(encoding='utf8').splitlines())
for name,length,digest in ui:
 f=bin/'ui'/name
 assert int(length)==f.stat().st_size and sha(f)==digest and sha(source/'ui'/name)==digest, name
 add(f,'ui/'+name)
add(bin/'ui/payload-manifest.txt','ui/payload-manifest.txt')
for name,path in list(files.items()):
 if name.startswith('ui/'):add(path,'ui-recovery/'+name[3:])
# Retire only exact stock files in prior releases, never unknown or modified
# files. Include recovery counterparts because Setup expands those from UI.
retired_source=bin/'generated/ayu_retired_ui.txt'
assert retired_source.is_file(), 'Missing slim UI build manifest'
# These six previously shipped files are excluded from the public source
# because their redistribution rights are restricted or unconfirmed. Retire
# only the exact verified bytes from the previous installer, never a user edit.
removed_assets={
 'assets/fonts/GeosansLight.ttf':'ea0832b1a549c82ab2a0945ff456c41d134478a8337e1cf0201806bf84a96f40',
 'assets/fonts/Ruthligos.ttf':'3f080183223f55cc36eaee935541efa906386724f8df69e1a2ceb3fc24f7ad99',
 'assets/fonts/Anurati.otf':'9b6c41cb089ea9f682f177d2a5dc21e1828c39e6f20b9a4c11d999de912e00c3',
 'assets/fonts/Futurist Fixed-width.ttf':'fa56b33c155da968b982129f945a985637bbde3c6a132930d1f2ca21857f902a',
 'assets/notifications/off-work-squidward.wav':'f388de714b023581ce957b60ab5bf13e160e8f6dfbcdd834ba31230e4d884ab1',
 'assets/notifications/off-work-squidward.png':'17d67fa370c9d46eb83371b586ff97c33b6cc2111bc73ad5099859e0b6702a88',
}
seen_removed=set()
for line in retired_source.read_text(encoding='utf8').splitlines():
 digest,relative=line.split('  ',1)
 assert re.fullmatch(r'[a-f0-9]{64}',digest) and not relative.startswith('/') and '..' not in relative.split('/') and ':' not in relative and chr(92) not in relative
 if relative in removed_assets:
  assert digest==removed_assets[relative] and not (source/'ui'/relative).exists(), relative
  seen_removed.add(relative)
 else:
  assert sha(source/'ui'/relative)==digest,relative
 for prefix in ('ui/','ui-recovery/'):
  name=prefix+relative
  assert name not in files and not personal_payload(name)
  retired[name]=digest
assert seen_removed==set(removed_assets), 'Missing mandatory retired licensed assets'
assert len(retired)>300, 'Ayu slim UI was not staged'
assert not set(retired).intersection(files)
assert all(key in files for key in ('ui/music-desktop.js','ui/dynamic-island.js','ui/music.css','ui/todo-editor.html','ui/control-center.html'))
brand_retired=set()
for line in (here/'brand-retired.txt').read_text(encoding='utf8').splitlines():
 digest,name=line.split('  ',1)
 assert re.fullmatch(r'[a-f0-9]{64}',digest) and name not in files and not personal_payload(name)
 assert not name.startswith('/') and '..' not in name.split('/') and ':' not in name and chr(92) not in name
 brand_retired.add((name,digest))
(obj/'retired.txt').write_text(''.join(digest+'  '+name+'\n' for name,digest in sorted(set(retired.items())|brand_retired)),encoding='utf8')
assert 'ui/edition.js' in files
assert not [n for n in files if personal_payload(n) or n.casefold().startswith(('wallpaper-runtime/','ui/wallpaper','ui-recovery/wallpaper'))]
def write_manifest(filename):
 with (obj/filename).open('w',encoding='utf8',newline='\n') as f:
  for name,path in files.items():f.write(sha(path)+'  '+name+'\n')
write_manifest('uninstall.txt')
compile_dotnet(obj/'Uninstall.exe',obj/'uninstall.txt',True)
signing('SignFile',obj/'Uninstall.exe')
add(obj/'Uninstall.exe')
write_manifest('install.txt')
with zipfile.ZipFile(obj/'payload.zip','w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
 for name,f in files.items():
  if not name.startswith('ui-recovery/'):z.write(f,name)
setup=obj/f'{product}-x64-Setup.exe'
compile_dotnet(setup,obj/'install.txt')
signing('SignFile',setup)
expected={name:sha(path) for name,path in files.items()}
def verify_setup(installer):
 print('Installer',installer,installer.stat().st_size,sha(installer),flush=True)
 with tempfile.TemporaryDirectory(prefix='ayu-readback-') as temp:
  test=Path(temp)
  def extract():
   return subprocess.run([str(installer),'--extract-only',str(test)],capture_output=True,timeout=100,creationflags=subprocess.CREATE_NO_WINDOW)
  result=extract()
  if result.returncode:raise RuntimeError(result.stderr.decode('utf-8','replace'))
  actual={f.relative_to(test).as_posix():sha(f) for f in test.rglob('*') if f.is_file()}
  if actual!=expected:raise RuntimeError('Extracted file set or content mismatch: '+installer.name)
  if extract().returncode!=1:raise RuntimeError('Nonempty destination was not refused: '+installer.name)
  print('Verified unpacked files:',len(actual),', UI:',len(ui),', nonempty destination refused',flush=True)
verify_setup(setup)
src=obj/f'{product}-source.zip'
with zipfile.ZipFile(src,'w',zipfile.ZIP_DEFLATED,compresslevel=5) as z:
 for folder in ['native-rebuild','edition','docs','.github']:
  for f in sorted((root/folder).rglob('*')):
   if f.is_file() and source_allowed(f):
    z.write(f,'Ayu/'+f.relative_to(root).as_posix())
 for name in ['.gitattributes','.gitignore','LICENSE','Build.cmd','BUILDING.md','THIRD-PARTY.md','SOURCE-REVISION.txt','README.md','CHANGELOG.md','AYU.md','CONTRIBUTING.md','PRIVACY.md','SECURITY.md','RELEASING.md']:
  if not (root/name).is_file(): raise RuntimeError('Missing release document: '+name)
  z.write(root/name,'Ayu/'+name)
with zipfile.ZipFile(src) as z:
 assert z.testzip() is None
 print('Source',len(z.namelist()),src.stat().st_size,sha(src))
checksum=obj/f'{product}-SHA256.txt'
checksum.write_text(''.join(sha(f)+'  '+f.name+'\n' for f in [setup,src]),encoding='ascii')
for f in (setup,src,checksum):
 dest=out/f.name
 with dest.open('xb') as handle: 
  with f.open('rb') as source_handle: shutil.copyfileobj(source_handle,handle)
 if sha(dest)!=sha(f): raise RuntimeError('Output copy hash mismatch: '+dest.name)
print('Release artifacts verified and saved:',out,flush=True)

