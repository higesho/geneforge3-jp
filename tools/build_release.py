"""配布 ZIP を作る。  python -I tools/build_release.py 番号 版   例: 2 v1.0
ZIP: dsound.dll と geneforgeN_jp/（jp_patch.bin、対訳表、ini、README.txt）"""
import os, shutil, sys, zipfile
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); n, ver = sys.argv[1:3]
key = f'geneforge{n}_jp'; S = f'{R}/dist/Geneforge{n}_JP_{ver}'
if os.path.isdir(S): shutil.rmtree(S)
os.makedirs(f'{S}/{key}'); shutil.copy2(R + '/src/dsound.dll', S)
for f in os.listdir(R + '/out'): shutil.copy2(f'{R}/out/{f}', f'{S}/{key}')
for f, enc in (('README.txt', 'utf-8-sig'), (key + '.ini', 'ascii')):
    t = open(f'{R}/dist_src/{f}', encoding='utf-8').read().replace('__VERSION__', ver).replace('__PAGE_URL__', f'https://higesho.github.io/geneforge{n}-jp/')
    open(f'{S}/{key}/{f}', 'w', encoding='cp932' if f.endswith('ini') else enc, newline='\r\n').write(t)
with zipfile.ZipFile(S + '.zip', 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, _, fs in os.walk(S):
        for f in sorted(fs): z.write(d + '/' + f, os.path.relpath(d + '/' + f, S).replace('\\', '/'))
print(os.path.getsize(S + '.zip')); print('\n'.join(zipfile.ZipFile(S + '.zip').namelist()))
