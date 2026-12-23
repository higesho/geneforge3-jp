# Geneforge 3 日本語化パッチ

Spiderweb Software の RPG「Geneforge 3」（Steam 版）を日本語で遊べるようにする非公式パッチです。会話・本・クエスト・アイテム・画面の文字・操作説明・地名まで、ゲーム内のほぼすべての文章を日本語にします。

- **紹介ページ**: https://higesho.github.io/geneforge3-jp/
- **ダウンロード**: [Releases](https://github.com/higesho/geneforge3-jp/releases/latest) の `Geneforge3_JP_<版>.zip`
- **スパイダーウェブ作品の日本語化（作品一覧）**: https://higesho.github.io/spiderweb-ja/

![タイトル画面](docs/img/title.jpg)

## 使い方
1. ZIP の中身（`dsound.dll` と `geneforge3_jp` フォルダ）をゲームのフォルダ（`Geneforge 3.exe` のある場所）にコピーする
2. Steam からゲームを起動する

ゲームの元のファイルは書き換えません。元に戻すときは、コピーしたファイルとフォルダを削除します。詳しくは ZIP 内の `geneforge3_jp/README.txt` か紹介ページを見てください。

Steam 版（Windows、v1.0S）で動作を確認しています。DLL は必要な場所を検索して見つけるので GOG 版など他の版でも動く見込みですが、動作は未確認です（対応できない版では日本語化を自動で止め、英語のまま起動します）。

## 翻訳の規模
| 対象 | 件数 |
|---|---|
| 会話・本・イベント・説明の文 | 11,090 |
| 人物・創造体・アイテム・能力の名前 | 1,096 |
| 地名・地図の場所の名前 | 91 |
| 画面・メッセージ・操作説明 | 1,693 |
| 文字入りの画像 | 47 枚 |

## 中身
- `src/` — `dsound.dll`（プロキシ DLL）。文字コードとフォントの切り替え、ファイルの差し替え、exe 内の文字列の置き換え。`build.bat` で配布版、`build.bat test` で試験用（配布しない）
- `tools/` — 文章の抽出・検査・組み立て、文字入りの絵の描き直し、差分パッチと配布 ZIP の作成

訳文はリポジトリには置いていません。配布 ZIP に入っています。

## 不具合・誤訳の報告
表示の崩れ、誤訳、不自然な言い回しなどは [Issues](https://github.com/higesho/geneforge3-jp/issues) にお寄せください。

## 免責
本パッチは非公式のファン翻訳であり、Spiderweb Software とは関係ありません。使用は自己責任でお願いします。Geneforge は Spiderweb Software の商標です。
