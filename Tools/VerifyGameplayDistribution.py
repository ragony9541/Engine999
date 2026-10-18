"""Verify current editor ZIP and single-file game without system Ruby/Qt on PATH."""
from pathlib import Path,PurePosixPath
import ctypes,hashlib,json,os,subprocess,sys,time,zipfile
sys.stdout.reconfigure(encoding='utf-8')
root=Path(__file__).resolve().parents[1]
build=root/'out/build';runtime=build/'x64-Release/bin';archive=build/'게임 배포 테스트/EngineStudio.zip';game=build/'GameplayDemo.exe'
destination=build/f'gameplay-distribution-check-{time.time_ns()}'
assert destination.resolve().is_relative_to(build.resolve())
required=['Engine.exe','Editor.exe','Shaders/Cube.hlsl','Assets/Studio/Worker.rb','Assets/Studio/Gameplay.rb','Assets/Studio/GameServices.rb','Assets/GameplayAdvancedDemo/Assets/Models/Mannequin.E999','Assets/GameplayAdvancedDemo/Assets/Models/Mannequin_textures/texture_0.png','Assets/GameplayAdvancedDemo/Scripts/Player.rb','Docs/Gameplay.md']
required.append('Docs/ProductionTools.md')
required.extend(['nvflow.dll','nvflowext.dll','physx-flow.license.txt','Docs/FlowD3D12.md'])  # NVIDIA Flow fluids (D3D12 backend)
required.extend(['Docs/DLSS.md','sl.license.txt','nvngx_dlss.license.txt','sl.interposer.dll','sl.dlss.dll','sl.dlss_g.dll','sl.reflex.dll','sl.pcl.dll','sl.common.dll','nvngx_dlss.dll','nvngx_dlssg.dll','Assets/RtDlssDemo/Scripts/Engine.rb'])
hashes={}
with zipfile.ZipFile(archive) as package:
 for name in package.namelist():
  path=PurePosixPath(name);assert not path.is_absolute() and '..' not in path.parts
 for name in required:
  source=runtime/name;packed=package.read('EngineStudio/'+name);digest=hashlib.sha256(packed).hexdigest();assert digest==hashlib.sha256(source.read_bytes()).hexdigest(),name;hashes[name]=digest
 package.extractall(destination)
environment=os.environ.copy();system=ctypes.create_unicode_buffer(32768)
assert ctypes.windll.kernel32.GetSystemDirectoryW(system,len(system));environment['PATH']=system.value
for name in ['RUBYOPT','RUBYLIB','GEM_HOME','GEM_PATH','QT_PLUGIN_PATH','QT_QPA_PLATFORM_PLUGIN_PATH']:environment.pop(name,None)
report={'archive':str(archive),'game':str(game),'extracted':str(destination),'hashes':hashes,'runs':{}}
def run(name,command,cwd):
 result=subprocess.run([str(v) for v in command],cwd=cwd,env=environment,capture_output=True,timeout=180,creationflags=subprocess.CREATE_NO_WINDOW)
 output=(result.stdout+result.stderr).decode('utf-8',errors='replace');(build/f'gameplay-{name}.log').write_text(output,encoding='utf-8');report['runs'][name]=result.returncode
 assert result.returncode==0,(name,result.returncode,output[-1500:]);print(name+': passed')
packed=game.read_bytes()
for name in (b'D3D12Preview/',b'PureRtNeural.cso',b'disney.ns.bin'):assert name not in packed,name  # preview runtime is development-only
run('package-verify',[game,'--package-verify'],build)
run('package-smoke',[game,'--package-smoke'],build)
kit=destination/'EngineStudio'
run('editor-isolated',[kit/'Editor.exe','--studio-smoke','--character-lab-smoke','--advanced-character-lab','--production-tools-smoke',kit/'Assets/GameplayAdvancedDemo/Gameplay.e999project'],kit)
run('dlss-editor-isolated',[kit/'Editor.exe','--studio-smoke','--rt-dlss-smoke',kit/'Assets/RtDlssDemo/Gallery.e999project'],kit)
run('dlss-package-verify',[build/'RtDlssDemo.exe','--package-verify'],build)
run('dlss-package-smoke',[build/'RtDlssDemo.exe','--package-smoke'],build)
(build/'gameplay-distribution-verification.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
print('Current runtime, scripts, hair model / texture and documentation hashes match the ZIP; isolated game and editor passed.')
