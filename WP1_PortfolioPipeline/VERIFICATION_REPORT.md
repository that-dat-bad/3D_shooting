# WP1 ポートフォリオ自動収集パイプライン 検証・設計レポート

## 1. 実装構成

`WP1_PortfolioPipeline/` に第1回〜第7回の統合最終版を実装しました。

- [PortfolioPipeline.ps1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/PortfolioPipeline.ps1): 環境確認、設定検証、作品ループ、エラー制御、`finally` 後始末
- [config.psd1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/config.psd1): 共通出力設定 (`output`) と作品リスト (`works`)
- [requirements.txt](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/requirements.txt): `google-api-python-client`, `google-auth-httplib2`, `google-auth-oauthlib`
- [.gitignore](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/.gitignore): `Generated`, `Intermediate`, `lib/credentials.json`, `lib/token.json`, `TestGitRepo.git/`
- [lib/ConfigAssert.ps1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/lib/ConfigAssert.ps1): `Assert-Config`（必須項目・排他取得元・ローカルパス存在チェック）
- [lib/FileUtils.ps1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/lib/FileUtils.ps1): `Assert-PathUnderAllowedRoot`, `Recreate-Directory`, `Copy-ItemWithExclude`, `Expand-AndFlattenArchive`
- [lib/BuildUtils.ps1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/lib/BuildUtils.ps1): `Find-MSBuildPath`
- [lib/PipelineTasks.ps1](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/lib/PipelineTasks.ps1): `Invoke-PipelineTask`, `Get-SourceFromGit`, `Get-SourceFromLocal`, `Deploy-SourceSafely`, `Download-ProgramSpec`, `Deploy-ExecutableFromZip`, `Deploy-ExecutableFromLocal`, `Invoke-MSBuildAndDeploy`, `Test-ExecutableSmoke`
- [lib/download_file.py](file:///c:/forClass/25B/25B_GE_CG/WP1_PortfolioPipeline/lib/download_file.py): `GoogleDriveClient`（読み取り専用スコープ、`token.json` 再利用・更新、スライドの PDF 変換、`.part` 一時書き込みによる原子保存）

---

## 2. 検証結果サマリー（実測）

| 検証項目 | 実行条件・コマンド | 実測結果 |
|---|---|---|
| 文字コード (BOM) | 全 `.ps1` / `.psd1` の先頭バイト確認 | 6ファイルすべて `EF BB BF`（BOM付き UTF-8） |
| Python 構文 | `python -m py_compile lib\download_file.py` | 終了コード `0` |
| `.gitignore` 判定 | `git check-ignore -v` | `Generated`, `Intermediate`, `lib/credentials.json`, `lib/token.json`, `TestGitRepo.git` すべて除外一致 |
| 通常実行（全作品・`-SkipDownload`） | `.\PortfolioPipeline.ps1 -SkipDownload -NonInteractive` | 終了コード `0`。初回実行時に `requirements.txt` から依存ライブラリを自動導入し、`import googleapiclient, google_auth_oauthlib` が成功。`01_GitWork`（commit `8680168`）と `02_LocalWork`（MSBuild ビルド＋`SampleApp.exe` 3秒スモークテスト）が成功し、`Intermediate` は自動削除された |
| 単一作品実行＋中間保持 | `-TargetWork 02_LocalWork -SkipDownload -KeepIntermediate -NonInteractive` | 終了コード `0`。`Intermediate\work_02\msbuild.log` の生成・保持を確認 |
| 存在しない作品指定 | `-TargetWork 99_NotFound -SkipDownload -NonInteractive` | 終了コード `1`（対象作品未一致でエラー停止） |
| `requirements.txt` 欠損 | 一時リネームして実行 | 終了コード `1`（Step 3 `catch` で停止、即座に復元） |
| `Assert-Config` 検証 | Git+Local同時指定 / 不在ローカルパス / 空 `works` | いずれも処理開始前に例外送出して停止 |
| Git クローン失敗時の保護 | 無効 URL で `-TargetWork 01_GitWork` 実行 | `git clone` 終了コード `128` を検知して終了コード `1` で停止。既存の `Generated\LE3X_99_SHI_MEI_WORK\01_GitWork\ソースコード\README.md` は保持 |
| MSBuild 失敗時のログ残存 | `#error IntentionalBuildErrorForTest` を一時挿入して実行 | 終了コード `1` で停止し、`Intermediate\work_02\msbuild.log` に `error C1189` を残したまま保持 |
| ZIP フラット化・除外展開 | `Expand-AndFlattenArchive` テスト | 単一トップフォルダ `AppRoot` をフラット化し、`app.exe`・`data\cfg.txt` を残しつつ `Thumbs.db` を除外 |

※ Google Drive 実通信（OAuth ブラウザ認証・実ファイル ID ダウンロード）は認証情報未配置のため `-SkipDownload` で切り分け検証済み。

---

## 3. 各回「実装・検証課題」に対する設計説明

### 第1回：環境確認と依存ライブラリの自動インストール
- **確認の切り分け**: コマンド自体の不在（`try-catch`）、外部コマンド失敗（`$LASTEXITCODE`）、実際のインポート可否（`python -c "import ..."`）の3段階で判定している。`pip install` 後も再度 `import` チェックを実行し、「完了表示だけでなく実際に読み込めること」を保証する設計とした。
- **エンコーディング・実行ポリシー**: PowerShell 5.1 向けに全 `.ps1` / `.psd1` を BOM 付き UTF-8 で保存。環境では `LocalMachine` の実行ポリシーが `RemoteSigned` であったためローカルスクリプトが実行可能。

### 第2回：提出フォルダの作成と Git リポジトリ取得
- **`Intermediate` と `Generated` の分離**: クローンやビルド途中の不完全なファイルを `Generated` へ置かないため、作業は `Intermediate\work_XX\Source` で完結させ、成功後のみ `Generated` へ配置する。
- **`--depth 1` の採用判断**: 提出物収集では最新スナップショットのみが必要で、通信量・容量を抑えられるため `--depth 1` を採用した。一方で過去コミット調査ができなくなるため、`.git` 削除前に `git rev-parse --short HEAD` を出力へ記録し、取得時点を追跡できるようにしている。
- **削除の安全ガード**: `Recreate-Directory` および後始末に `Assert-PathUnderAllowedRoot` を導入し、許可ルート（`$PSScriptRoot` や `$intermediateDir`、`workDir`）配下であることを検証してから削除する。

### 第3回：設定ファイルの外部化とデータ駆動設計
- **スキーマと検証境界**: `output` 欠落・必須項目空・`work_folder_name` 空・重複は開始前に `Assert-Config` で即停止する。
- **`works = @()` の扱い**: 本パイプラインは「提出用パッケージの一式生成」が目的のため、0件のまま成功扱いになると提出漏れに気付けないリスクがある。そのため `Assert-Config` で空配列をエラーとして停止する方針を採用した。
- **`-TargetWork` の挙動**: 未一致時に全作品処理へフォールバックしないよう、ループ後に `$matchedTarget` を確認して未一致なら例外で停止する。

### 第4回：作品収集機能の拡充：ローカルコピー
- **取得元の選択基準（再現性・証跡）**:
  - **Git クローン (`01_GitWork`)**: URL とコミット ID (`8680168`) で取得元と版を共有・再現したい作品に採用。
  - **ローカルコピー (`02_LocalWork`)**: 未公開の制作物やローカル専用ビルド資材を扱う作品に採用。
- **置換順序による保護**: `Deploy-SourceSafely` で `Copy-ItemWithExclude` により `_staging_source` へ除外コピーを完了させてから、成功時のみ既存の `$destProjPath` を削除して `Move-Item` で置き換える。そのため取得・コピー段階の失敗では既存成果物が消えない（実際に無効 Git URL テストで既存 `README.md` の残存を確認）。

### 第5回：除外処理の高度化とモジュール化
- **除外規則と根拠**:
  - ドット始まり (`^\..*`: `.git`, `.vscode`)：バージョン管理情報・IDE 個人設定の混入防止
  - `desktop.ini`, `Thumbs.db`, `__MACOSX`：OS が自動生成する不要メタデータの除外
  - `*.pdb`：デバッグシンボルによるサイズ肥大・ローカルパス情報の除外
  - **追加規則 `*.log`, `*.tmp`**：開発中の実行ログや一時キャッシュが提出ソースに混入するのを防ぐため追加
- **対照ファイル（残す例）の検証**: 除外規則が過剰に効かないことを確かめるため、`TestLocalWork` に `config/app_settings.json`（実行設定）、`src/nested/helper.h`（入れ子ソース）、`docs/README.md`・`docs/changelog.md`（説明資料、`*.log` に誤一致しない確認用）を配置し、すべて階層を保って残ることを確認した。

### 第6回：異言語連携と Google Drive API 連携
- **PowerShell ↔ Python 契約**: PowerShell から `file_id` と `output_dir` を渡し、Python は成功時終了コード `0`・失敗時非 `0` と標準エラー出力を返す。`download_file.py` 側では `.part` 一時ファイルへ書き込んで成功時のみ `replace()` するため、ネットワーク切断・認証失敗時に破損ファイルが保存先に残らない。
- **OAuth 認証情報の保護**: 最小権限スコープ `drive.readonly` のみを要求し、`lib/credentials.json` と `lib/token.json` は `.gitignore` で追跡除外している。
- **非対話環境での運用案**: ブラウザ認証 (`run_local_server`) は対話実行を前提とするため、CI や自動実行環境では事前に対話環境で取得した `token.json` をシークレットストア経由で安全に配布するか、サービスアカウント（読み取り専用権限で対象フォルダのみ共有）へ切り替える構成とする。

### 第7回：パイプラインの堅牢化と自動検証
- **失敗時の方針**: 提出物一式の完全性を担保するため、共通関数 `Invoke-PipelineTask` が例外を捕捉して原因を付与し、メイン処理では**最初の失敗で全体停止**する方針とした。
- **ログ・中間成果物の扱い**: `finally` ブロックは `$pipelineSucceeded -and -not $KeepIntermediate` の場合のみ `Intermediate` を削除する。これにより MSBuild 失敗時は `Intermediate\work_XX\msbuild.log` が残り原因調査が可能で、正常終了時は自動掃除される。
- **スモークテストの保証範囲と運用ルール**:
  - `Test-ExecutableSmoke` が保証するのは「EXE が存在し、起動後 3 秒以内に異常終了（非 0 クラッシュ）しないこと」と「終了後のプロセス回収」まで。
  - 画面描画・操作性・セーブデータ読込・ネットワーク通信などの機能要件は、別途手動の受入テストで確認する。
  - `-SkipDownload` / `-SkipBuild` / `-SkipSmokeTest` は開発中の切り分け専用とし、最終提出物の生成時は全フラグを外してフル実行することを運用ルールとする。
