param(
    [string]$TargetWork = $null,
    [switch]$SkipDownload,
    [switch]$SkipBuild,
    [switch]$SkipSmokeTest,
    [switch]$KeepIntermediate,
    [switch]$NonInteractive
)

$ErrorActionPreference = 'Stop'
$requirementsFileName = 'requirements.txt'
$configFileName = 'config.psd1'

function Wait-ExitPrompt {
    if (-not $NonInteractive) {
        Read-Host "終了するには Enter キーを押してください..." | Out-Null
    }
}

Write-Host '--- 環境確認を開始します ---'

# Step 1. Python の確認
Write-Host 'Step 1: Python の確認中...'
try {
    $oldEAP = $ErrorActionPreference
    $ErrorActionPreference = 'SilentlyContinue'
    $pythonVersion = (& python --version 2>&1)
    $pyExit = $LASTEXITCODE
    $ErrorActionPreference = $oldEAP
    if ($pyExit -ne 0 -or [string]::IsNullOrWhiteSpace($pythonVersion)) {
        throw "python --version failed (exit: $pyExit)"
    }
    Write-Host "OK: $pythonVersion"
} catch {
    $ErrorActionPreference = 'Stop'
    Write-Host '失敗: Python が見つかりません' -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

# Step 2. Git の確認
Write-Host 'Step 2: Git の確認中...'
try {
    $oldEAP = $ErrorActionPreference
    $ErrorActionPreference = 'SilentlyContinue'
    $gitVersion = (& git --version 2>&1)
    $gitExit = $LASTEXITCODE
    $ErrorActionPreference = $oldEAP
    if ($gitExit -ne 0 -or [string]::IsNullOrWhiteSpace($gitVersion)) {
        throw "git --version failed (exit: $gitExit)"
    }
    Write-Host "OK: $gitVersion"
} catch {
    $ErrorActionPreference = 'Stop'
    Write-Host '失敗: Git が見つかりません' -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

# Step 3. 依存ライブラリの準備
Write-Host 'Step 3: 依存ライブラリの確認中...'
try {
    $reqFile = Join-Path $PSScriptRoot $requirementsFileName
    if (-not (Test-Path -LiteralPath $reqFile)) {
        throw "$requirementsFileName が見つかりません。"
    }

    $oldEAP = $ErrorActionPreference
    $ErrorActionPreference = 'SilentlyContinue'
    & python -c "import googleapiclient, google_auth_oauthlib" 2>$null
    $installed = ($LASTEXITCODE -eq 0)
    $ErrorActionPreference = $oldEAP

    if (-not $installed) {
        Write-Host '未導入: インストールを開始します'
        $oldEAP = $ErrorActionPreference
        $ErrorActionPreference = 'SilentlyContinue'
        & python -m pip install -r $reqFile --upgrade --no-warn-script-location 2>$null | Out-Null
        $pipExit = $LASTEXITCODE
        $ErrorActionPreference = $oldEAP
        if ($pipExit -ne 0) {
            throw "pip install が終了コード $pipExit で失敗しました。"
        }

        $oldEAP = $ErrorActionPreference
        $ErrorActionPreference = 'SilentlyContinue'
        & python -c "import googleapiclient, google_auth_oauthlib" 2>$null
        $verified = ($LASTEXITCODE -eq 0)
        $ErrorActionPreference = $oldEAP
        if (-not $verified) {
            throw "インストール後のライブラリ読み込み確認に失敗しました。"
        }
        Write-Host 'インストール完了'
    } else {
        Write-Host '導入済み'
    }
} catch {
    $ErrorActionPreference = 'Stop'
    Write-Host "失敗: $($_.Exception.Message)" -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

Write-Host '--- 環境確認と準備が完了しました ---'

# モジュール読み込み
$libDir = Join-Path $PSScriptRoot 'lib'
. (Join-Path $libDir 'ConfigAssert.ps1')
. (Join-Path $libDir 'FileUtils.ps1')
. (Join-Path $libDir 'BuildUtils.ps1')
. (Join-Path $libDir 'PipelineTasks.ps1')

$pyScriptPath = Join-Path $libDir 'download_file.py'

# 設定読込・検証
$configPath = Join-Path $PSScriptRoot $configFileName
if (-not (Test-Path -LiteralPath $configPath)) {
    Write-Host "失敗: $configFileName が見つかりません。" -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

try {
    $config = Import-PowerShellDataFile -Path $configPath
    Assert-Config -Config $config -RootPath $PSScriptRoot
} catch {
    Write-Host "設定エラー: $($_.Exception.Message)" -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

$generatedDir = Resolve-ConfigPath -Path $config.output.generated_dir -RootPath $PSScriptRoot
$zipName = $config.output.zip_name
$workDir = Join-Path $generatedDir $zipName
$intermediateDir = Join-Path $PSScriptRoot 'Intermediate'

try {
    if (-not (Test-Path -LiteralPath $generatedDir)) {
        New-Item -Path $generatedDir -ItemType Directory -Force | Out-Null
    }
    if (-not (Test-Path -LiteralPath $workDir)) {
        New-Item -Path $workDir -ItemType Directory -Force | Out-Null
    }
    Recreate-Directory -Path $intermediateDir -AllowedRoot $PSScriptRoot
} catch {
    Write-Host "収集用フォルダの準備に失敗しました。原因: $($_.Exception.Message)" -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
}

$pipelineSucceeded = $false
try {
    $matchedTarget = $false
    $workIndex = 1

    foreach ($work in @($config.works)) {
        if (-not [string]::IsNullOrEmpty($TargetWork) -and $work.work_folder_name -ne $TargetWork) {
            $workIndex++
            continue
        }

        $matchedTarget = $true
        Write-Host "`n=== 作品処理開始: $($work.work_folder_name) ===" -ForegroundColor Cyan

        $workPath = Join-Path $workDir $work.work_folder_name
        if (-not (Test-Path -LiteralPath $workPath)) {
            New-Item -Path $workPath -ItemType Directory -Force | Out-Null
        }

        $projFolder = if ([string]::IsNullOrEmpty($config.output.project_folder_name)) {
            'ソースコード'
        } else {
            $config.output.project_folder_name
        }
        $execFolder = if ([string]::IsNullOrEmpty($config.output.executable_folder_name)) {
            '実行ファイル'
        } else {
            $config.output.executable_folder_name
        }

        $interWorkPath = Join-Path $intermediateDir ("work_{0:00}" -f $workIndex)
        New-Item -Path $interWorkPath -ItemType Directory -Force | Out-Null
        $interSourcePath = Join-Path $interWorkPath 'Source'

        if (-not [string]::IsNullOrEmpty($work.git_repository_url)) {
            Invoke-PipelineTask `
                -Message 'Git リポジトリをクローン中...' `
                -Action {
                    Get-SourceFromGit `
                        -RepoUrl $work.git_repository_url `
                        -CloneDestPath $interSourcePath `
                        -AllowedRoot $intermediateDir
                } `
                -ErrorMessage "作品 '$($work.work_folder_name)' の Git 取得に失敗しました。"
        } else {
            Invoke-PipelineTask `
                -Message 'ローカルソースを一時領域へコピー中...' `
                -Action {
                    Get-SourceFromLocal `
                        -LocalPath $work.local_source_path `
                        -DestPath $interSourcePath `
                        -RootPath $PSScriptRoot `
                        -AllowedRoot $intermediateDir
                } `
                -ErrorMessage "作品 '$($work.work_folder_name)' のローカルソース取得に失敗しました。"
        }

        Invoke-PipelineTask `
            -Message '提出用ソースコードを配置中...' `
            -Action {
                Deploy-SourceSafely `
                    -SourceDir $interSourcePath `
                    -WorkPath $workPath `
                    -ProjFolder $projFolder `
                    -AllowedRoot $workDir
            } `
            -ErrorMessage "作品 '$($work.work_folder_name)' のソース配置に失敗しました。"

        if (-not $SkipDownload) {
            if (-not [string]::IsNullOrEmpty($work.google_drive_file_id)) {
                Invoke-PipelineTask `
                    -Message '説明資料をダウンロード中...' `
                    -Action {
                        Download-ProgramSpec `
                            -SpecId $work.google_drive_file_id `
                            -WorkPath $workPath `
                            -PyScriptPath $pyScriptPath
                    } `
                    -ErrorMessage "作品 '$($work.work_folder_name)' の説明資料ダウンロードに失敗しました。"
            }

            if (-not [string]::IsNullOrEmpty($work.google_drive_zip_id)) {
                Invoke-PipelineTask `
                    -Message '実行ファイル ZIP をダウンロード・展開中...' `
                    -Action {
                        Deploy-ExecutableFromZip `
                            -ZipId $work.google_drive_zip_id `
                            -WorkPath $workPath `
                            -ExecFolder $execFolder `
                            -PyScriptPath $pyScriptPath `
                            -AllowedRoot $workDir
                    } `
                    -ErrorMessage "作品 '$($work.work_folder_name)' の実行ファイル ZIP 配置に失敗しました。"
            }
        }

        if (-not [string]::IsNullOrEmpty($work.local_executable_path)) {
            Invoke-PipelineTask `
                -Message 'ローカル実行ファイルを配置中...' `
                -Action {
                    Deploy-ExecutableFromLocal `
                        -LocalPath $work.local_executable_path `
                        -WorkPath $workPath `
                        -ExecFolder $execFolder `
                        -RootPath $PSScriptRoot `
                        -AllowedRoot $workDir
                } `
                -ErrorMessage "作品 '$($work.work_folder_name)' のローカル実行ファイル配置に失敗しました。"
        }

        if (-not [string]::IsNullOrEmpty($work.project_msbuild_target_path) -and -not $SkipBuild) {
            Invoke-PipelineTask `
                -Message 'MSBuild でビルドして成果物を配置中...' `
                -Action {
                    Invoke-MSBuildAndDeploy `
                        -Work $work `
                        -WorkIndex $workIndex `
                        -WorkPath $workPath `
                        -ProjFolder $projFolder `
                        -ExecFolder $execFolder `
                        -IntermediateBaseDir $intermediateDir `
                        -AllowedRoot $workDir
                } `
                -ErrorMessage "作品 '$($work.work_folder_name)' のビルドに失敗しました。"
        }

        if (-not $SkipSmokeTest) {
            $requireSmoke = $false
            if ($null -ne $work.require_smoke_test) {
                $requireSmoke = [bool]$work.require_smoke_test
            }
            Invoke-PipelineTask `
                -Message '起動確認テスト (スモークテスト) を実行中...' `
                -Action {
                    Test-ExecutableSmoke `
                        -WorkPath $workPath `
                        -ExecFolder $execFolder `
                        -TestExecutableName $work.test_executable_name `
                        -WaitSeconds 3 `
                        -RequireExecutable $requireSmoke
                } `
                -ErrorMessage "作品 '$($work.work_folder_name)' の起動確認テストに失敗しました。"
        }

        $workIndex++
    }

    if (-not [string]::IsNullOrEmpty($TargetWork) -and -not $matchedTarget) {
        throw "対象作品 '$TargetWork' が設定にありません。"
    }

    $pipelineSucceeded = $true
    Write-Host "`n--- 全パイプライン処理が正常終了しました ---" -ForegroundColor Green
} catch {
    Write-Host "`nパイプライン失敗: $($_.Exception.Message)" -ForegroundColor Red
    Wait-ExitPrompt
    exit 1
} finally {
    if ($pipelineSucceeded -and -not $KeepIntermediate -and (Test-Path -LiteralPath $intermediateDir)) {
        Assert-PathUnderAllowedRoot -Path $intermediateDir -AllowedRoot $PSScriptRoot
        Remove-Item -LiteralPath $intermediateDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}

Wait-ExitPrompt
