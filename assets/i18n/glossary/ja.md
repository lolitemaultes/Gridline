# Gridline glossary: Japanese (ja)

Terms used in `assets/i18n/ja.po`. New translations follow this table.

## Conventions

- **Style:** neutral UI style. Labels, buttons, menu items and checkboxes are nouns or plain forms
  (「〜を追加」「〜を許可」「〜する」). Status messages and tooltips that are full sentences end in
  です／ます (「〜しました」「〜できません」「〜します」). Requests to the user use 「〜してください」.
  Never use だ／である, and never use honorific or humble forms (「〜させていただきます」).
- **Address:** don't address the user directly. Avoid 「あなた」 except where the English is a
  placeholder for the user's own name (「あなたの名前」).
- **Katakana long vowels:** follow the Microsoft style guide. Words from English -er/-or/-ar endings get ー:
  フォルダー, ブラウザー, バッファー, コントローラー, エディター, パラメーター, ポインター, レイテンシー, ユーザー.
  Words ending in -ry don't get ー: ライブラリ, リカバリ, メモリ, カテゴリ.
- **Compound katakana:** no middle dot or space between words (ミキサートラック, ピアノロール).
  The exceptions are lists, which use 「・」 or 「、」.
- **Punctuation:** use full-width 「、」「。」「：」 inside Japanese sentences. Keep the ASCII 「: 」 where the English has
  a label-colon pattern (「ホーム: 最近のプロジェクト」). Use half-width parentheses with a leading space
  around English or placeholder content, as in 「新規パターン (F4)」. Keep 「...」 exactly as the English has it.
- **Key names:** these stay in Latin letters, exactly as the code prints them (`keys::format`, `keys::withKeys`):
  Ctrl, Alt, Shift, Space, Esc, Enter, Del, Tab, F1–F12, Num +. Japanese PC keyboards print these
  names in Latin letters. Don't use スペース or エスケープ in key names. "Typing keyboard" (the computer keyboard
  played as a piano) is PCキーボード.
- **Width:** a CJK character is about as wide as two Latin letters. For labels under ~16 characters, keep the
  translation's display width at or under ~1.4× the English. Where no shorter standard term exists, the
  standard katakana term wins over an invented abbreviation.
- **Names:** Gridline, plugin product names (Trio Synth, Plasma, Tideline, ...), file formats (WAV, FLAC,
  MIDI, DAWproject, .flp) and FL Studio stay untranslated. Gridline's own look names (Classic, Graphite,
  Hairline, Lumen, Slate) are shown in katakana (クラシック, グラファイト, ヘアライン, ルーメン, スレート).

## DAW vocabulary

| English | 日本語 | Notes |
|---|---|---|
| track (playlist) | トラック | Playlist rows and generic tracks. |
| mixer track | ミキサートラック | Never ミキサーチャンネル. "Mixer tracks (stems)" is ミキサートラック (ステム). |
| insert (mixer insert track) | インサート | The mixer's insert track/slot. The verb "insert" is 挿入. |
| send | センド | A mixer send. Not 送信 (that is "send a message"). |
| bus | バス | |
| channel | チャンネル | Not チャネル. |
| channel rack | チャンネルラック | |
| pattern | パターン | In the FL sense: a block of notes/steps placed in the playlist. |
| playlist | プレイリスト | The arrangement window. |
| arrangement | アレンジメント | Not アレンジ. Used for both "Arrangement" and "Arrangements". |
| clip | クリップ | |
| region | リージョン | |
| mixer | ミキサー | |
| plugin | プラグイン | |
| preset | プリセット | |
| sample | サンプル | Both an audio file and the sample time unit (「%d サンプル」). |
| sampled / multisample instrument | サンプル音源 / マルチサンプル音源 | File-based instruments only. Elsewhere use インストゥルメント. |
| instrument | インストゥルメント | Plugin category and channel kind. |
| effect | エフェクト | |
| note | ノート | Musical notes. The Notes *page* (free text) would be メモ. See the open question in the report. |
| piano roll | ピアノロール | |
| step sequencer / step | ステップシーケンサー / ステップ | |
| automation | オートメーション | |
| tempo | テンポ | BPM stays BPM. |
| tap tempo / tempo tapper | タップテンポ | |
| bar (measure) | 小節 | 「2小節」 has no space. Never バー. |
| beat | 拍 | |
| tick (PPQ unit) | ティック | |
| time signature / meter | 拍子 | |
| project | プロジェクト | |
| song | ソング | 「ソングモード」「デモソング」. Never 曲 inside UI terms. |
| song position / playhead | 再生位置 | |
| render | レンダリング | Rendering audio from the project. |
| export | エクスポート | Never 書き出し. This includes the File > Export submenu items. |
| import | インポート | |
| freeze | フリーズ | 「フリーズしたオーディオ」. |
| undo / redo | 元に戻す / やり直す | Windows standard. "Undo history" is 操作履歴. |
| revert (settings confirm) | 元に戻す | Paired with Keep (維持), as in the Windows display-settings confirmation. |
| slice | スライス | |
| split | 分割 | |
| join | 結合 | |
| consolidate | 統合 | |
| crop / trim | トリミング / トリム | "Crop clip" is クリップをトリミング. The Trim tool is トリム. |
| envelope | エンベロープ | |
| knob | ノブ | |
| fader | フェーダー | |
| mute / unmute | ミュート / ミュート解除 | |
| solo / unsolo | ソロ / ソロ解除 | |
| arm (for recording) | 録音待機 | 「選択トラックを録音待機」「ディスク録音待機」. Don't use the bare アーム. |
| record / recording | 録音 | Recording automation is オートメーションを録音. |
| count-in | カウントイン | |
| loop | ループ | |
| cycle | サイクル | |
| marker | マーカー | |
| snap | スナップ | |
| quantize | クオンタイズ | |
| velocity | ベロシティ | |
| pan | パン | |
| volume | 音量 | 「マスター音量」. |
| pitch | ピッチ | |
| transpose | トランスポーズ | |
| swing / groove | スイング / グルーヴ | |
| chord / chord progression | コード / コード進行 | |
| root note / scale | ルートノート / スケール | |
| arpeggiate | アルペジオ化 | |
| articulate | アーティキュレーション | |
| metronome | メトロノーム | |
| latency | レイテンシー | |
| buffer size | バッファーサイズ | |
| sample rate | サンプルレート | |
| delay compensation | 遅延補正 | |
| stem | ステム | |
| transport | トランスポート | |
| template | テンプレート | |
| backup / autosave | バックアップ / 自動保存 | |
| zipped project | 圧縮プロジェクト | |
| project bones | プロジェクトの骨組み | The project file plus its MIDI/data files, without the heavy audio. |
| Track Receipt | トラックレシート | Feature name. The spreadsheet sheet names stay English because the file uses them. |
| live mode / pads | ライブモード / パッド | |
| macro | マクロ | |

## UI words

| English | 日本語 | Notes |
|---|---|---|
| Settings | 設定 | |
| Options | オプション | |
| Cancel | キャンセル | |
| Apply | 適用 | |
| Accept | 適用 | Accepting a tool's or AI assistant's result. |
| Keep | 維持 | Only in "Keep these settings?" confirmations. |
| OK | OK | |
| Close / Dismiss | 閉じる | |
| Save / Save as... | 保存 / 名前を付けて保存... | |
| Don't save | 保存しない | |
| Open... / Open recent | 開く... / 最近使ったファイル | |
| New | 新規 | 「新規パターン」. |
| Delete / Remove | 削除 | |
| Rename | 名前を変更 | |
| Duplicate / Clone | 複製 / クローン | Both appear in the same menus, so they need different words. |
| Copy / Cut / Paste | コピー / 切り取り / 貼り付け | |
| Select all / Deselect | すべて選択 / 選択解除 | |
| Reset | リセット | |
| Restore | 復元 | |
| default | デフォルト | 「デフォルトテンプレート」「デフォルトのショートカット」. Don't use 既定 or 初期設定 for "default". |
| file / folder | ファイル / フォルダー | |
| browser | ブラウザー | |
| window | ウィンドウ | |
| tooltip | ツールチップ | |
| shortcut / keyboard shortcut | ショートカット / キーボードショートカット | |
| command | コマンド | |
| layout | レイアウト | |
| theme | テーマ | |
| interface | インターフェース | |
| colour | カラー / 色 | カラー in labels (ランダムカラー). 色 inside sentences (「チャンネルの色」). |
| welcome screen | ようこそ画面 | |
| help / quick help | ヘルプ / クイックヘルプ | |
| log | ログ | |
| script / scripting | スクリプト | |
| enable / disable | 有効 / 無効 | Activate/Deactivate is 有効化 / 無効化. |
| on / off | オン / オフ | |
| auto / automatic | 自動 | |
| none | なし | |
| all | すべて | 全〜 only in short compounds such as 「全チャンネルのミュート解除」. |
| untitled | 無題 | |
| right-click | 右クリック | |
| zoom in / zoom out | 拡大 / 縮小 | |
| drag | ドラッグ | |
| collaborator | 共同編集者 | |

## Words with two senses (K-545b)

The code gives each sense its own entry (`C_("context", "text")`, msgctxt in the catalogue): translate each for its sense.

| English | Sense (msgctxt) | ja |
|---|---|---|
| Tick | tracker time | ティック |
| Tick | checkbox | チェック |
| Notes | musical notes | ノート |
| Notes | text notes | メモ |
| Join | join regions | 結合 |
| Join | collab session | 参加 |
| Back | go back | 戻る |
| Back | depth | 奥 |
| Time | time format | 時間 |
| Time | clock time | 時刻 |
| Time | duration | タイム |
| Step | grid step | ステップ |
| Step | step shape | ステップ |
| Root note | scale root | ルート |
| Root note | sample root key | ルートノート |
| Smooth | curve shape | スムーズ |
| Smooth | smoothing | スムージング |
| Start | begin | 開始 |
| Start | start position | 開始 |
| Trim | input gain | トリム |
| Trim | sample trim | トリム |
| Invert | chord inversion | 転回 |
| Invert | flip | 反転 |
| Cut | clipboard | 切り取り |
| Cut | cutoff | カットオフ |
| Cut | choke group | Cut |
| Cut | render tail | カット |
| Cut | slice | カット |

- **Cut (K-545c):** five senses. The choke-group field keeps "Cut" next to its untranslated "Cut By".

- **Gap fill (K-545d):** Tideline, Terrace, Kerf and Patch Player strings found untranslated in the sweep shots. Bend and Glide stay as in English (ja in katakana); "Repeats" is abbreviated where the step-lane buttons are narrow.
