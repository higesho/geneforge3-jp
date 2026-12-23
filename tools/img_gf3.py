"""Redraw the English text of the Geneforge 3 pictures in Japanese (BIZ UDPGothic, SIL OFL).
usage: python -I tools/img_gf3.py     (reads ../_backup_original/Data, writes img_out/)"""
import os, sys
import numpy as np, cv2
from PIL import Image, ImageDraw, ImageFont, ImageFilter
H = os.path.dirname(os.path.abspath(__file__)) + '/../'
SRC, OUT, FONT = H + '../_backup_original/Data/', H + 'img_out/', H + 'work/fonts/BIZUDPGothic-Bold.ttf'
MINCHO = H + 'work/fonts/BIZUDMincho-Regular.ttf'
FILES = {f.upper(): f for f in os.listdir(SRC)}
INK = (52, 8, 6)
W = (255, 255, 255)

def font(s): return ImageFont.truetype(FONT, s)

def mask_text(size, x, y, w, h, text, px, align='l'):
    """one line, vertically centred in (x,y,w,h); the size goes down until it fits the width"""
    while px > 8 and font(px).getlength(text) > w: px -= 1
    f = font(px); m = Image.new('L', size, 0)
    tw = f.getlength(text); x += {'l': 0, 'c': (w - tw) / 2, 'r': w - tw}[align]
    a, d = f.getmetrics()
    ImageDraw.Draw(m).text((round(x), round(y + (h - a - d) / 2)), text, font=f, fill=255)
    return m, px

def grad(size, y0, y1, stops):
    g = np.zeros((size[1], size[0], 3), np.uint8); n = len(stops) - 1
    for y in range(size[1]):
        t = min(.9999, max(0, (y - y0) / max(1, y1 - y0))) * n; i = int(t)
        g[y] = [stops[i][k] + (stops[i + 1][k] - stops[i][k]) * (t - i) for k in range(3)]
    return Image.fromarray(g)

def to_pal(rgb, pimg):
    pal = np.array((pimg.getpalette() + [0] * 768)[:768], np.int32).reshape(-1, 3)
    used = np.unique(np.array(pimg)); cand = pal[used]
    a = np.array(rgb.convert('RGB'), np.int32).reshape(-1, 3)
    c, inv = np.unique(a, axis=0, return_inverse=True)
    idx = used[((c[:, None] - cand[None]) ** 2).sum(2).argmin(1)]
    # pure white is the transparent colour: only pure white may map to it
    nw = [i for i, u in enumerate(used) if tuple(pal[u]) != W]
    idx2 = used[nw][((c[:, None] - cand[nw][None]) ** 2).sum(2).argmin(1)]
    iswhite = (c == 255).all(1); idx = np.where(iswhite, idx, idx2)
    o = Image.fromarray(idx[inv.reshape(-1)].reshape(rgb.size[1], rgb.size[0]).astype(np.uint8), 'P')
    o.putpalette(pimg.getpalette()); return o

def load(n):
    p = Image.open(SRC + FILES[f'G{n}.BMP']); return p, p.convert('RGB')

def save(n, im, pimg):
    out = to_pal(im, pimg) if pimg.mode == 'P' else im.convert(pimg.mode)  # 'L': gray pictures must stay 8 bit
    assert out.size == pimg.size and out.mode == pimg.mode
    out.save(OUT + FILES[f'G{n}.BMP'])

def paste(im, colour, m):
    im.paste(colour if isinstance(colour, Image.Image) else Image.new('RGB', im.size, colour), (0, 0), m)

# ---- help panels: white boxes to clear, then lines (x, y, w, h, text, px[, align])
P = {}
def panel(n, clear, lines, ink=INK): P[n] = (clear, lines, ink)
T = 20   # heading size
S = 13   # body size
def rows(x, y, w, *t, px=S, step=16, al='l'): return [(x, y + step * i, w, 16, u, px, al) for i, u in enumerate(t) if u]
panel(190, [(8,2,272,28),(60,39,238,72),(60,72,234,104),(60,104,227,136)], [(10,3,260,24,'アイテムを拾う・使う',T)] + rows(63,39,170,
  '1. 拾うには、ここにある','アイテムをクリックする。','2. 装備するには、ここに','置く。','3. しまうには、背負い袋の','ここに置く。'))
panel(191, [(0,2,281,28),(43,40,259,72),(43,72,276,90),(6,110,182,126),(6,126,147,142)], [(2,3,270,24,'アイテムを置く・使う',T)] + rows(45,40,212,
  '1. 地面に置くには、クリックして','持ち上げる。') + rows(45,72,226,'2. 「地面」のところに置く。') + rows(8,110,172,'薬やポッドなどを使うには、') + rows(8,126,138,'「使う」ボタンを押す。'))
panel(192, [(2,0,150,28),(158,4,300,26),(2,28,195,46),(230,58,318,92),(8,116,62,133),(54,133,103,150),(91,116,149,133),(137,133,192,150)], [
  (6,3,150,24,'呪文を唱える',T),(162,7,140,18,'呪文を唱えるには……',S),(8,29,184,16,'1. 呪文のボタンを押す。',S),
  (232,60,86,16,'2. 唱える呪文',S),(232,76,86,16,'を選ぶ。',S),
  (8,117,54,16,'戦闘',S,'c'),(56,133,46,16,'精神',S,'c'),(92,117,56,16,'祝福',S,'c'),(138,133,52,16,'治癒',S,'c')])
panel(193, [(4,2,165,30),(4,30,165,63),(4,63,172,79),(4,79,216,96),(4,96,190,127),(4,127,176,143),(4,143,190,160)], [(7,4,155,24,'創造体を作る',T)] + rows(8,31,157,
  '創造体を作るには……','1. 種類を選ぶ。','（最初は1種類だけ。）') + rows(8,79,206,'2. 必要なら能力を伸ばす。') + rows(8,95,180,'（技能名をクリックすると','説明が出る。）') +
  rows(8,127,168,'3. チェックボタンを押す。') + rows(8,143,180,'（やめるときはXボタン。）'))
panel(194, [(2,0,120,19),(2,19,113,45),(2,45,150,68),(2,68,150,90),(2,90,124,101),(2,101,132,115)], [(4,2,115,16,'創造体を作る',14)] +
  rows(5,20,104,'作るには……','1. 種類を選ぶ。','（最初は1種類だけ。）',px=11,step=11) + rows(5,54,143,'2. 必要なら能力を伸ばす。','（技能名をクリックすると','説明が出る。）',px=11,step=11) +
  rows(5,88,118,'3. チェックボタンを押す。',px=11) + rows(5,99,125,'（やめるときはXボタン。）',px=11))
panel(196, [(4,2,146,29),(4,29,147,76),(4,92,147,126),(224,11,436,45)], [(7,4,138,24,'隊の一覧',T)] + rows(8,29,138,'キャラクターを','クリック（か1～8キー）','して選ぶ。') +
  rows(8,93,138,'0キーを押すと、','全員を選べる。') + rows(227,13,208,'枠で囲むと、一度に何人もの','キャラクターを選べる。'))
panel(197, [(2,2,140,29),(2,29,143,64),(156,50,292,100)], [
  (7,4,130,24,'日誌',T),(7,30,135,16,'このボタンを押すと',S),(7,46,135,16,'日誌が開く。',S),
  (158,52,132,16,'クエスト、メモ、',S),(158,68,132,16,'特別なアイテムを',S),(158,84,132,16,'すべて見られる。',S)])
panel(210, [(2,2,195,29),(2,29,162,60),(2,60,142,78),(151,62,260,112),(2,139,142,157)], [
  (7,4,185,24,'ゲームのセーブ',T)] + rows(7,29,150,'セーブするには……','1. ディスクのボタン','（かEscキー）を押す。') + rows(153,64,106,'3. 名前を入れ、','チェックボタン','を押す。') + rows(7,140,135,'2. セーブを選ぶ。'))
panel(212, [(2,2,236,28),(2,28,180,62),(2,62,181,94),(2,147,172,166)], [
  (4,3,230,24,'新しいゲームを始める',T),(4,29,164,16,'手早く始めるには……',S),
  (4,62,174,16,'1. 好みでキャラクターの',S),(4,78,160,16,'種類をクリックする。',S),(4,148,167,16,'2. チェックボタンを押す。',S)])
panel(213, [(2,2,234,27),(2,27,172,42),(16,138,164,172),(174,88,294,120),(174,120,267,136),(174,136,272,170)], [
  (4,3,228,23,'技能を伸ばす',T),(4,27,168,16,'キャラクターを鍛えるには……',S)] + rows(18,139,146,'1. 人物の情報ボタン','を押す。') + rows(176,89,118,'2. 「+」を押して','伸ばす。') + rows(176,121,91,'3. チェックで','変更を','確定する。'))
panel(215, [(2,2,172,30),(62,30,175,82)], [
  (7,4,165,24,'戦闘を終える',T),(66,33,106,16,'平和のボタンを',S),(66,49,106,16,'押すと、戦闘を',S),(66,65,106,16,'終えられる。',S)])
panel(216, [(2,2,172,26),(2,26,222,58),(38,127,132,142),(186,122,414,141),(2,144,424,161)], [
  (8,3,165,23,'攻撃のしかた',T),(8,26,212,16,'1. ふだん使う攻撃を選ぶ',S),(8,42,212,16,'（武器か呪文）。',S),
  (40,127,58,15,'武器',S,'c'),(100,127,32,15,'呪文',S,'c'),(190,123,222,16,'2. 敵をクリックして攻撃する。',S),
  (10,144,410,16,'注意: 攻撃呪文を一度唱えるまで、攻撃用の呪文は表示されない。',12)])
panel(217, [(2,0,220,22),(2,98,186,114),(2,114,310,163),(310,130,424,163)], [
  (4,0,216,22,'クイック呪文ボタン',T),(5,98,180,16,'呪文を登録するには:',S),(22,114,288,16,'1. 4つのクイック呪文ボタンのどれかを押す。',S),
  (22,130,390,16,'2. 覚えている呪文の一覧が出る。',S),(36,146,380,16,'その中から1つ選ぶ。',S)])
panel(218, [(3,8,164,42),(3,58,150,75),(3,76,163,90),(3,90,130,106),(3,106,70,124)], rows(5,9,158,'魔法の金床を','使うには:') + rows(5,58,144,'1. 合成するアイテムを') +
  rows(5,74,154,'鍛造台に置く。') + rows(5,90,124,'2. 「合成」を押す。') + rows(5,106,120,'3. うまくいくよう祈る。'))
panel(219, [(8,2,178,30),(49,33,174,82)], [(12,4,160,24,'アイテムを拾う',T)] + rows(51,33,122,'持ち物ボタンか','「g」キーを押すと、','アイテムを拾える。'))
panel(186, [(2,2,236,28),(18,28,224,92),(18,92,276,106)], [(5,3,230,24,'アイテムのクイック使用枠',18)] + rows(20,28,203,'クイック使用枠を使うには:','1. 武器や使えるアイテムを','持ち上げ、4つの枠のどれか','に置く。') +
  rows(20,91,254,'2. ゲーム画面でアイテムをクリックする。'))
panel(187, [(2,2,300,28),(5,28,192,45),(5,45,119,62)], [(6,3,290,24,'はじめての創造体を作る',T)] + rows(6,28,184,'最初の創造体を作るには、') + rows(6,44,112,'このボタンを押す。',px=12))
c166 = ((15,67,['呪い','祝福','減速','加速','毒']),(81,131,['気絶','魅了','酸','恐怖','守護']),
        (145,215,['精神防護','魅力','エッセンスの盾','エッセンスの鎧','防護']),(230,298,['耐性','増強','厚い皮膚','幻惑']))
panel(166, [(80,2,206,22)] + [(a,24,b,92) for a,b,_ in c166], [(60,3,180,18,'魔法の効果',15,'c')] +
  [(a+1,23+13.6*i,b-a-1,14,t,12) for a,b,l in c166 for i,t in enumerate(l)])
panel(167, [(180,20,330,112)], [(186,23+17*i,140,17,t,14) for i,t in enumerate(['A - 地形画面','B - メッセージ欄','C - ボタン','D - 隊の一覧','E - 自動マップ'])])
panel(185, [(160,28,330,104)], [(167,32+17*i,150,17,t,14) for i,t in enumerate(['A - 地面のアイテム','B - 装備中のアイテム','C - クイック使用枠','D - 背負い袋'])])
panel(168, [(36,6,98,28),(36,28,100,60),(136,2,188,31),(136,33,188,60),(222,6,300,28),(222,31,300,60)], [
  (37,7,62,16,'拾う',12),(37,30,62,15,'日誌・特別な',11),(37,44,62,15,'品・クエスト',11),(138,3,50,15,'相手を',12),(138,16,50,15,'攻撃',12),
  (138,32,50,15,'近接',12),(138,45,50,15,'攻撃',12),(224,7,75,16,'創造体を作る',12),(224,31,75,15,'クイック呪文',11),(224,45,75,15,'（未設定）',11)])
panel(169, [(2,0,157,17),(24,85,118,102)], [(3,1,154,16,'ふだんの攻撃ボタン:',13),(26,86,54,15,'武器',12,'c'),(82,86,34,15,'呪文',12,'c')])
panel(188, [(28,8,89,36),(28,50,88,70),(115,8,176,36),(115,50,177,70),(203,10,277,30)], [
  (30,8,58,13,'セーブ／',11),(30,21,58,13,'ロード／終了',11),(30,52,58,15,'操作説明',12),(117,8,58,13,'隊形を',12),(117,21,58,13,'変える',12),(117,52,60,15,'戦闘終了',12),(205,12,70,15,'戦闘開始',12)])

def panels():
    for n, (clear, lines, ink) in P.items():
        pimg, im = load(n); d = ImageDraw.Draw(im)
        for b in clear: d.rectangle((b[0], b[1], b[2] - 1, b[3] - 1), fill=W)
        if n == 218:                      # screenshot part: "On Forge:" and the Combine button
            a = cv2.cvtColor(np.array(im), cv2.COLOR_RGB2BGR); ms = np.zeros(a.shape[:2], np.uint8); ms[4:18, 209:279] = (a[4:18, 209:279].astype(int).sum(2) < 640) * 255
            im.paste(Image.fromarray(cv2.cvtColor(cv2.inpaint(a, cv2.dilate(ms, np.ones((3, 3), np.uint8)), 3, cv2.INPAINT_TELEA), cv2.COLOR_BGR2RGB)))
            m, _ = mask_text(im.size, 212, 3, 74, 14, '鍛造台:', 12); paste(im, ink, m)
            button(im, (224, 130, 268, 143), 12)
        for l in lines:
            m, px = mask_text(im.size, l[0], l[1], l[2], l[3], l[4], l[5], *(l[6:]))
            if px < l[5]: print('small', n, l[5], px, l[4])
            paste(im, ink, m)
        save(n, im, pimg)

def button(im, box, px, text='合成', light=(255, 214, 222)):
    """replace the light 'Combine' letters inside box"""
    x0, y0, x1, y1 = box; a = cv2.cvtColor(np.array(im), cv2.COLOR_RGB2BGR); ms = np.zeros(a.shape[:2], np.uint8)
    s = a[y0:y1, x0:x1].astype(int); g = s[:, :, 1]
    ms[y0:y1, x0:x1] = ((g > 120) | (s.sum(2) < 230)) * 255
    ms = cv2.dilate(ms, np.ones((3, 3), np.uint8)); keep = np.zeros_like(ms); keep[y0:y1, x0:x1] = 255
    im.paste(Image.fromarray(cv2.cvtColor(cv2.inpaint(a, ms & keep, 3, cv2.INPAINT_TELEA), cv2.COLOR_BGR2RGB)))
    m, _ = mask_text(im.size, x0, y0, x1 - x0, y1 - y0, text, px, 'c')
    paste(im, (110, 10, 40), ImageChopsOffset(m, 1, 1)); paste(im, light, m)

def ImageChopsOffset(m, dx, dy):
    o = Image.new('L', m.size, 0); o.paste(m, (dx, dy)); return o

# ---- headings: orange gradient letters on white
HEAD = {150:'創造体を作る',151:'キャラクターの作成',152:'能力値',153:'特殊能力',155:'ゲームのセーブ',156:'ゲームのロード',
        159:'記録',160:'ジーンフォージ3 操作説明',164:'製品登録'}
ORANGE = [(232,148,52), (196,88,14), (140,44,2)]
def headings():
    for n, t in HEAD.items():
        pimg, im = load(n); w, h = im.size; im = Image.new('RGB', im.size, W)
        m, _ = mask_text(im.size, 3, 0, w - 6, h, t, 26)
        b = m.getbbox(); paste(im, grad(im.size, b[1], b[3], ORANGE), m); save(n, im, pimg)
    pimg, im = load(161); w, h = im.size; r = Image.new('RGB', (h, w), W)       # written upwards
    m, _ = mask_text(r.size, 4, 0, h - 8, w, '読み込み中……', 44); b = m.getbbox()
    paste(r, grad(r.size, b[1], b[3], ORANGE), m); save(161, r.transpose(Image.ROTATE_90), pimg)
    pimg, im = load(220); ImageDraw.Draw(im).rectangle((0, 0, 330, 27), fill=W)
    m, _ = mask_text(im.size, 6, 2, 320, 25, '冒険はまだ続く……', 21); b = m.getbbox()
    paste(im, grad(im.size, b[1], b[3], [(150,70,80), (50,12,16)]), m); save(220, im, pimg)

def glossy(im, x, y, w, h, t, px, align='c', edge=(28, 8, 0)):
    m, _ = mask_text(im.size, x, y, w, h, t, px, align)
    e = m.filter(ImageFilter.MaxFilter(3)); b = m.getbbox()
    paste(im, edge, e.point(lambda v: 255 if v > 90 else 0))
    paste(im, grad(im.size, b[1], b[3], [(250,196,96), (240,150,44), (214,100,24)]), m)

def menu():
    pimg, im = load(158)
    Y = (0, 46, 92, 140, 186)
    for r, (a, b) in enumerate((('新しいゲーム','ゲームのロード'),('操作説明','設定'),('購入方法','製品登録'),('クレジット','終了'))):
        y0 = Y[r]
        for x0, x1 in ((2, 256), (260, 514)): ImageDraw.Draw(im).rectangle((x0, y0 + 2, x1, Y[r + 1] - 2), fill=W)
        glossy(im, 6, y0 + 4, 246, 38, a, 28, 'l'); glossy(im, 262, y0 + 4, 246, 38, b, 28, 'r')
    save(158, im, pimg)
    pimg, im = load(133); d = ImageDraw.Draw(im)
    d.rectangle((47, 3, 75, 17), fill=(88, 18, 40)); d.rectangle((86, 3, 113, 17), fill=(176, 140, 150))
    for x, c in ((42, (245,147,12)), (80, (232,206,160))):
        m, _ = mask_text(im.size, x, 0, 38, 18, '購入', 13, 'c'); paste(im, c, m)
    button(im, (125, 5, 175, 21), 15)
    ImageDraw.Draw(im).rectangle((1, 205, 95, 229), fill=W)
    glossy(im, 3, 205, 90, 25, '移動', 23, 'l', edge=(120, 20, 10))
    save(133, im, pimg)

def erase(im, box, dark=False, grow=5, th=None):
    """inpaint letters (light, or dark on light ground) inside box"""
    x0, y0, x1, y1 = box; a = cv2.cvtColor(np.array(im), cv2.COLOR_RGB2BGR); g = a.astype(int).sum(2) // 3
    ms = np.zeros(a.shape[:2], np.uint8); r = g[y0:y1, x0:x1]
    ms[y0:y1, x0:x1] = ((r < (th or 95)) if dark else (r > (th or 185))) * 255
    ms = cv2.dilate(ms, np.ones((grow, grow), np.uint8))
    im.paste(Image.fromarray(cv2.cvtColor(cv2.inpaint(a, ms, 4, cv2.INPAINT_TELEA), cv2.COLOR_BGR2RGB)))

def label(im, cx, cy, t, px, col=(255, 255, 246), glow=(8, 22, 34)):
    w = font(px).getlength(t); m, _ = mask_text(im.size, cx - w / 2, cy - px, w + 4, px * 2, t, px)
    g = m.filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.GaussianBlur(1.4)).point(lambda v: min(255, int(v * 1.5)))
    paste(im, glow, g); paste(im, col, m)

BROWN, SAND = (58, 38, 14), (238, 214, 160)
def maps():
    M = {231: [((30,40,156,90),0,'グリーンウッド島',(92,64),17),((54,163,103,197),0,'ケンティア砦',(79,180),12)],
         232: [((211,283,260,303),0,'サン・ルー',(236,293),13),((97,312,242,344),0,'ハーモニー島',(168,327),20)],
         233: [((569,152,660,176),1,'ドーナルの砦',(614,163),13),((325,364,498,398),1,'ドーナル島',(411,380),24)],
         234: [((194,250,322,284),0,'ガル島',(258,266),24),((415,211,486,231),0,'ストーンスパイア',(451,221),13)],
         235: [((14,169,161,201),0,'槍の島',(80,184),22),((238,118,290,140),2,'氷の果て',(264,129),13)],
         238: [((4,3,298,38),0,'',(0,0),0)]}
    for n, L in M.items():
        pimg, im = load(n)
        for box, k, t, c, px in L:
            if k == 1: erase(im, box, True, 9)
            elif k == 2: erase(im, box, False, 3, 250); 
            else: erase(im, box)
            if t: label(im, *c, t, px, *((BROWN, SAND) if k == 1 else ()))
        if n == 238:
            for y, t in ((12, '赤いエリア: 未制圧　　緑のエリア: 制圧済み'), (28, '行き先をクリックし、「移動」を選んでください。')):
                w = font(12).getlength(t); label(im, 7 + w / 2, y, t, 12)
        save(n, im, pimg)
    pimg, im = load(180); s = im.load()
    im.paste(im.crop((2, 329, 232, 397)), (2, 480))
    for x, y, t, px in ((12, 481, '灰の諸島', 22), (8, 508, 'シェイパー評議会地質調査', 15), (8, 527, '記号M1845C　4055年', 15)):
        m, _ = mask_text(im.size, x, y, 224, px + 5, t, px)
        paste(im, W, m.filter(ImageFilter.MaxFilter(5))); paste(im, (0, 0, 0), m)
    save(180, im, pimg)

# ---- creation surveys: (box, centre x, lines); boxes are in the coordinates of a 820-pixel enlargement
Z = 820 / 550
SURVEY = {
 225: (['創造体調査　4007年　型番9015','クローバグ［第51世代・第2設計］','権限: 全階級'], [
  ((16,96,294,196),155,'基体: 砂漠のサソリ','基体からの改変は','平均を大きく下回る'),((498,96,752,274),625,'用途: 近接戦闘','高速、重装甲','知能は最小限','副用途: 掘削'),
  ((530,285,804,416),667,'全高: 3スパン','全長: 12スパン','（端から端まで）','全重: 80ストーン','変異性: 中程度'),((146,262,216,286),181,'尾節'),((176,310,262,332),219,'毒針'),
  ((334,402,492,425),412,'頭胸部'),((454,506,626,575),540,'物をつかむ「尾」','（腹部の延長）'),((684,594,800,615),742,'鋏角'),((564,688,662,711),612,'腹部'),
  ((24,683,242,760),133,'体温: 自己発熱','（新しい設計のみ）'),((288,656,442,705),365,'移動方法: 歩行'),((262,729,478,780),369,'外皮: キチン質','脱皮は不定期')]),
 226: (['創造体調査　4119年　型番20022','ヴリッシュ［第45世代・第12設計］','権限: 師'], [
  ((18,90,402,113),160,'基体: 不明（過去の遺産）'),((288,164,482,213),385,'背筋に沿って','呼吸孔'),((503,99,738,230),620,'用途: 戦闘、集団制御','あらゆる種類の','精神波','体は脆弱'),
  ((50,223,152,272),101,'感覚茎'),((354,257,556,360),454,'暴走傾向: 中程度','生来の知能を','いくらか持つ'),((326,516,486,594),406,'触手は','エネルギーの導管'),
  ((90,551,278,628),184,'移動方法: 浮遊','（魔法の補助あり）'),((48,656,332,734),190,'体温: エッセンス放射','極端な温度に耐えない'),((50,753,340,804),196,'外皮: 標準的な哺乳類','湿らせておくこと'),
  ((434,632,744,764),589,'体高: 4スパン','触手の長さ: 8スパン','全重: 80ストーン','変異性: 体は最小、','触手は大')]),
 227: (['創造体調査　4108年　型番19143','アーティラ［第91世代・第17設計］','権限: 中級'], [
  ((26,103,320,126),172,'基体: 不明'),((16,164,168,208),92,'吐出口'),((522,126,742,230),632,'用途: 遠距離戦闘','吐きかけて攻撃','体は脆弱'),
  ((498,256,778,358),638,'全高: 5スパン','全長: 12スパン','全重: 140ストーン','変異性: 最小'),((276,364,430,452),353,'精神は高度に洗練','暴走傾向は最小'),
  ((104,466,256,542),180,'移動方法:','横へのうねり'),((432,483,546,549),489,'多数の変種が','存在する'),((646,429,814,496),729,'牙は摩耗に','きわめて強い'),
  ((24,659,320,707),172,'体温: 最小限','（外へ放出）'),((60,722,278,771),169,'外皮: 鱗','年に2回脱皮'),((394,669,550,714),472,'成体は','10～12の体節')]),
 228: (['創造体調査　4053年　型番25（推定）','ドレイク［推定による概要調査］','権限: 禁止'], [
  ((92,90,418,164),255,'基体: フィオラ','極度の改変','外部素材の比率は高いと思われる'),((488,98,766,226),627,'用途:','この創造体は禁止！','発見しだい、','ただちに処分せよ！'),
  ((224,236,318,281),271,'翼: 退化'),((524,247,806,405),664,'推定の大きさ:','全高: 5スパン','全長: 12スパン','（頭から尾の先まで）','全重: 250ストーン','変異性: 不明'),
  ((24,449,116,493),70,'力を帯びた','息'),((282,453,364,521),323,'筋肉の','密度が高い'),((70,612,288,661),177,'体温: 自己発熱'),((46,676,306,751),176,'警告: 生来の知能が高く、','暴走傾向が強い'),
  ((312,725,564,802),437,'外皮: 爬虫類が基体','脱皮の頻度は不明'),((706,644,820,711),764,'よく発達','した指')])}
def surveys():
    for n, (head, blocks) in SURVEY.items():
        pimg, im = load(n); a = np.array(im); tot = a.astype(int).sum(2); ink = (tot < 480).astype(np.uint8)
        cnt, lab, st, _ = cv2.connectedComponentsWithStats(ink, connectivity=8)
        def wipe(box):
            x0, y0, x1, y1 = [v / Z for v in box]
            sel = np.zeros_like(ink); other = np.zeros_like(ink)
            for k in range(1, cnt):
                x, y, w, h, ar = st[k]
                if ar < 1500 and x >= x0 - 5 and y >= y0 - 4 and x + w <= x1 + 5 and y + h <= y1 + 4: sel[lab == k] = 1
                elif ar > 60: other[lab == k] = 1
            halo = cv2.dilate(sel, np.ones((7, 7), np.uint8)) & (1 - cv2.dilate(other, np.ones((3, 3), np.uint8)))
            a[(halo | sel) == 1] = 255
        for b in [(4, 4, 816, 40), (30, 40, 816, 82), (500, 780, 818, 818)] + [b[0] for b in blocks]: wipe(b)
        im = Image.fromarray(a); d = ImageDraw.Draw(im); INKC = (62, 48, 30)
        d.text((8, 6), head[0], font=ImageFont.truetype(MINCHO, 15), fill=INKC); d.text((30, 28), head[1], font=ImageFont.truetype(MINCHO, 23), fill=INKC)
        f = ImageFont.truetype(MINCHO, 15); d.text((541 - f.getlength(head[2]), 526), head[2], font=f, fill=INKC)
        for box, cx, *L in blocks:
            w = (box[2] - box[0]) / Z; px = 15
            while px > 11 and max(ImageFont.truetype(MINCHO, px).getlength(t) for t in L) > w + 6: px -= 1
            f = ImageFont.truetype(MINCHO, px); st_ = px + 3; y = (box[1] + box[3]) / 2 / Z - st_ * len(L) / 2 + 1
            for i, t in enumerate(L):
                x = cx / Z - f.getlength(t) / 2; x = max(2, min(x, 548 - f.getlength(t))); d.text((round(x), round(y + st_ * i)), t, font=f, fill=INKC)
        save(n, im, pimg)

if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True); panels(); headings(); menu(); maps(); surveys()
