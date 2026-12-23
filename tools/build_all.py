"""訳を組み立てて build_tree と out/ を作り、game_test* に置く。"""
import os,shutil,subprocess,sys,json,glob
R=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(R); sys.path.insert(0,'work')
sys.stdout.reconfigure(encoding='utf-8')
O='../_backup_original'; B='build_tree'; T='out'
os.makedirs(B+'/Data/Scripts',exist_ok=True); os.makedirs(T,exist_ok=True)
def run(*a):
    r=subprocess.run([sys.executable,'-I',*a],capture_output=True); s=(r.stdout+r.stderr).decode('utf-8','replace').strip().split('\n'); print('\n'.join(s[-6:]))
    if r.returncode: print('!! 終了コード',r.returncode,a[0])
run('tools/build_scripts.py',O+'/Data/Scripts','trans',B+'/Data/Scripts')
d=bytearray(open(O+'/Data/aGF3ScenData.dat','rb').read()); z=dict(l.split('=') for l in open('work/zones.txt',encoding='utf-8').read().split('\n') if l)
G={x['en']:x['ja'] for x in json.load(open('trans/glossary.json',encoding='utf-8'))}; n=0
for k in range(91):
    o=0xa00+k*0xbdc8; e=d[o:o+20].split(b'\0')[0].decode('cp1252'); j=z.get(e) or G.get(e)
    b=j.encode('euc_jp') if j else b''
    if not j or len(b)>19: print('地名NG',e,j); continue
    d[o:o+20]=b.ljust(20,b'\0'); n+=1
open(B+'/Data/aGF3ScenData.dat','wb').write(d); print('地名',n)
if os.path.isdir('img_out'):
    for f in glob.glob('img_out/*.BMP'): shutil.copy(f,B+'/Data/')
import struct
for f in glob.glob(B+'/Data/*.[bB][mM][pP]'):  # ゲームは 8 ビットの BMP しか読めない（違うと読み込みで落ちる）
    a,b=[struct.unpack_from('<iiHHI',open(x,'rb').read(34),18) for x in (f,O+'/Data/'+os.path.basename(f))]
    if a!=b: sys.exit(f'!! 画像の形式が元と違う {f} {a} {b}')
run('tools/make_patch.py',O,B,T+'/jp_patch.bin')
shutil.copy('exe_strings.tsv',T+'/geneforge3_jp_exe.tsv')
run('tools/strtab_tool.py','build','trans_str',T+'/geneforge3_jp_strtab.tsv')
import dialogs; dialogs.make(T+'/geneforge3_jp_dialogs.tsv')
for g in glob.glob('game_test*/geneforge3_jp'):
    for f in os.listdir(T): shutil.copy(T+'/'+f,g)
    print('配置',g)
