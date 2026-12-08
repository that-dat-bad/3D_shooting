function Invoke-PipelineTask {
    param(
        [string]$Message,
        [scriptblock]$Action,
        [string]$ErrorMessage
    )

    Write-Host "  -> $Message" -NoNewline
    try {
        & $Action
        Write-Host " OK" -ForegroundColor Green
    } catch {
        Write-Host " 失敗" -ForegroundColor Red
        throw "$ErrorMessage 原因: $($_.Exception.Message)"
    }
}

function Invoke-NativeCommand {
    param(
        [string]$Executable,
        [string[]]$Arguments,
        [switch]$SuppressOutput
    )

    $oldEAP = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'SilentlyContinue'
        if ($SuppressOutput) {
            & $Executable @Arguments *> $null
        } else {
            & $Executable @Arguments
        }
        return $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldEAP
    }
}

function Get-SourceFromGit {
    param(
        [string]$RepoUrl,
        [string]$CloneDestPath,
        [string]$AllowedRoot = $null
    )

    Recreate-Directory -Path $CloneDestPath -AllowedRoot $AllowedRoot

    $exitCode = Invoke-NativeCommand -Executable 'git' -Arguments @('clone', '--depth', '1', $RepoUrl, $CloneDestPath) -SuppressOutput
    if ($exitCode -ne 0) {
        throw "git clone が終了コード $exitCode で失敗しました。"
    }

    $oldEAP = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'SilentlyContinue'
        $commitId = (& git -C $CloneDestPath rev-parse --short HEAD 2>$null)
        if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($commitId)) {
            Write-Host " [commit: $commitId]" -NoNewline -ForegroundColor DarkGray
        }
    } finally {
        $ErrorActionPreference = $oldEAP
    }

    $gitDir = Join-Path $CloneDestPath '.git'
    if (Test-Path -LiteralPath $gitDir) {
        Remove-Item -LiteralPath $gitDir -Recurse -Force | Out-Null
    }
}

function Get-SourceFromLocal {
    param(
        [string]$LocalPath,
        [string]$DestPath,
        [string]$RootPath,
        [string]$AllowedRoot = $null
    )

    $resolvedPath = $LocalPath
    if (-not [System.IO.Path]::IsPathRooted($resolvedPath)) {
        $resolvedPath = [System.IO.Path]::GetFullPath((Join-Path $RootPath $resolvedPath))
    }

    if (-not (Test-Path -LiteralPath $resolvedPath)) {
        throw "指定されたローカルソースが見つかりません: $resolvedPath"
    }

    Recreate-Directory -Path $DestPath -AllowedRoot $AllowedRoot
    Copy-ItemWithExclude -Source $resolvedPath -Destination $DestPath
}

function Deploy-SourceSafely {
    param(
        [string]$SourceDir,
        [string]$WorkPath,
        [string]$ProjFolder,
        [string]$AllowedRoot = $null
    )

    $stagingPath = Join-Path $WorkPath '_staging_source'
    $destProjPath = Join-Path $WorkPath $ProjFolder

    try {
        Recreate-Directory -Path $stagingPath -AllowedRoot $AllowedRoot
        Copy-ItemWithExclude -Source $SourceDir -Destination $stagingPath

        if (Test-Path -LiteralPath $destProjPath) {
            if (-not [string]::IsNullOrEmpty($AllowedRoot)) {
                Assert-PathUnderAllowedRoot -Path $destProjPath -AllowedRoot $AllowedRoot
            }
            Remove-Item -LiteralPath $destProjPath -Recurse -Force | Out-Null
        }
        Move-Item -LiteralPath $stagingPath -Destination $destProjPath
    } catch {
        if (Test-Path -LiteralPath $stagingPath) {
            Remove-Item -LiteralPath $stagingPath -Recurse -Force -ErrorAction SilentlyContinue
        }
        throw
    }
}

function Download-ProgramSpec {
    param(
        [string]$SpecId,
        [string]$WorkPath,
        [string]$PyScriptPath
    )

    $exitCode = Invoke-NativeCommand -Executable 'python' -Arguments @($PyScriptPath, $SpecId, $WorkPath)
    if ($exitCode -ne 0) {
        throw "download_file.py が終了コード $exitCode で失敗しました。"
    }
}

function Deploy-ExecutableFromZip {
    param(
        [string]$ZipId,
        [string]$WorkPath,
        [string]$ExecFolder,
        [string]$PyScriptPath,
        [string]$AllowedRoot = $null
    )

    $tempZipDir = Join-Path $WorkPath 'temp_zip_extract'
    try {
        Recreate-Directory -Path $tempZipDir -AllowedRoot $AllowedRoot

        $exitCode = Invoke-NativeCommand -Executable 'python' -Arguments @($PyScriptPath, $ZipId, $tempZipDir)
        if ($exitCode -ne 0) {
            throw "download_file.py が終了コード $exitCode で失敗しました。"
        }

        $zipFiles = @(Get-ChildItem -LiteralPath $tempZipDir -Filter '*.zip' -File)
        if ($zipFiles.Count -ne 1) {
            throw "ZIP ファイルは 1 件である必要があります。検出数: $($zipFiles.Count)"
        }

        $destExecPath = Join-Path $WorkPath $ExecFolder
        Expand-AndFlattenArchive `
            -ZipPath $zipFiles[0].FullName `
            -TempExtractDir (Join-Path $tempZipDir 'extracted') `
            -DestinationDir $destExecPath `
            -AllowedRoot $AllowedRoot
    } finally {
        if (Test-Path -LiteralPath $tempZipDir) {
            Remove-Item -LiteralPath $tempZipDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

function Deploy-ExecutableFromLocal {
    param(
        [string]$LocalPath,
        [string]$WorkPath,
        [string]$ExecFolder,
        [string]$RootPath,
        [string]$AllowedRoot = $null
    )

    $resolvedPath = $LocalPath
    if (-not [System.IO.Path]::IsPathRooted($LocalPath)) {
        $resolvedPath = [System.IO.Path]::GetFullPath((Join-Path $RootPath $LocalPath))
    }

    if (-not (Test-Path -LiteralPath $resolvedPath)) {
        throw "指定されたローカルパスが見つかりません: $resolvedPath"
    }

    $destExecPath = Join-Path $WorkPath $ExecFolder
    if ((Test-Path -LiteralPath $resolvedPath -PathType Leaf) -and $resolvedPath -ilike '*.zip') {
        Expand-AndFlattenArchive `
            -ZipPath $resolvedPath `
            -TempExtractDir (Join-Path $WorkPath 'temp_local_zip_extract') `
            -DestinationDir $destExecPath `
            -AllowedRoot $AllowedRoot
    } else {
        Recreate-Directory -Path $destExecPath -AllowedRoot $AllowedRoot
        Copy-ItemWithExclude -Source $resolvedPath -Destination $destExecPath
    }
}

function Invoke-MSBuildAndDeploy {
    param(
        $Work,
        [int]$WorkIndex,
        [string]$WorkPath,
        [string]$ProjFolder,
        [string]$ExecFolder,
        [string]$IntermediateBaseDir,
        [string]$AllowedRoot = $null
    )

    $interWorkPath = Join-Path $IntermediateBaseDir ("work_{0:00}" -f $WorkIndex)
    $interProjPath = Join-Path $interWorkPath 'Source'
    $destProjPath = Join-Path $WorkPath $ProjFolder

    if (-not (Test-Path -LiteralPath $destProjPath)) {
        Deploy-SourceSafely -SourceDir $interProjPath -WorkPath $WorkPath -ProjFolder $ProjFolder -AllowedRoot $AllowedRoot
    }

    $msbuildPath = Find-MSBuildPath
    $msbuildTarget = Join-Path $interProjPath $Work.project_msbuild_target_path
    if (-not (Test-Path -LiteralPath $msbuildTarget)) {
        throw "ビルド対象が見つかりません: $msbuildTarget"
    }

    $configName = if ($Work.project_msbuild_configuration) {
        $Work.project_msbuild_configuration
    } else {
        'Release'
    }

    $logFilePath = Join-Path $interWorkPath 'msbuild.log'
    $msbuildArgs = @(
        $msbuildTarget,
        '/t:Build',
        '/m',
        "/p:Configuration=$configName",
        '/v:normal',
        '/nr:false',
        '/fl',
        "/flp:LogFile=$logFilePath;Verbosity=normal"
    )
    if ($Work.project_msbuild_platform) {
        $msbuildArgs += "/p:Platform=$($Work.project_msbuild_platform)"
    }

    $exitCode = Invoke-NativeCommand -Executable $msbuildPath -Arguments $msbuildArgs -SuppressOutput
    if ($exitCode -ne 0) {
        throw "MSBuild が終了コード $exitCode で失敗しました。ログ: $logFilePath"
    }

    $destExecPath = Join-Path $WorkPath $ExecFolder
    Recreate-Directory -Path $destExecPath -AllowedRoot $AllowedRoot

    $copyList = $Work.project_build_copy_list
    if ($copyList -and @($copyList).Count -gt 0) {
        foreach ($relItem in $copyList) {
            if ([string]::IsNullOrEmpty($relItem)) { continue }
            $resolvedSource = Join-Path $interProjPath $relItem
            if (-not (Test-Path -LiteralPath $resolvedSource)) {
                throw "コピー対象が見つかりません: $resolvedSource"
            }
            Copy-ItemWithExclude -Source $resolvedSource `
                -Destination (Join-Path $destExecPath (Split-Path $resolvedSource -Leaf))
        }
    } else {
        $outputPathRel = $Work.project_build_output_relative_path
        if ([string]::IsNullOrEmpty($outputPathRel)) {
            throw '出力フォルダの設定 (project_build_output_relative_path) が必要です。'
        }
        $resolvedOutputDir = Join-Path $interProjPath $outputPathRel
        if (-not (Test-Path -LiteralPath $resolvedOutputDir)) {
            throw "ビルド出力フォルダが見つかりません: $resolvedOutputDir"
        }
        Copy-ItemWithExclude -Source $resolvedOutputDir -Destination $destExecPath
    }
}

function Test-ExecutableSmoke {
    param(
        [string]$WorkPath,
        [string]$ExecFolder,
        [string]$TestExecutableName = $null,
        [int]$WaitSeconds = 3,
        [bool]$RequireExecutable = $false
    )

    $execDir = Join-Path $WorkPath $ExecFolder
    if (-not (Test-Path -LiteralPath $execDir)) {
        if ($RequireExecutable) {
            throw "実行ファイル用フォルダが見つかりません: $execDir"
        }
        return
    }

    if (-not [string]::IsNullOrEmpty($TestExecutableName)) {
        $exePath = Join-Path $execDir $TestExecutableName
    } else {
        $exeFiles = @(Get-ChildItem -LiteralPath $execDir -Filter '*.exe' -File)
        $exePath = if ($exeFiles.Count -gt 0) { $exeFiles[0].FullName } else { $null }
    }

    if ($null -eq $exePath -or -not (Test-Path -LiteralPath $exePath)) {
        if ($RequireExecutable) {
            throw "起動確認対象の EXE が見つかりません: $execDir"
        }
        return
    }

    $process = $null
    try {
        if (Get-Command Unblock-File -ErrorAction SilentlyContinue) {
            Unblock-File -Path $exePath -ErrorAction SilentlyContinue
        }
        $process = Start-Process -FilePath $exePath `
            -WorkingDirectory $execDir -PassThru -WindowStyle Minimized `
            -ErrorAction Stop
        Start-Sleep -Seconds $WaitSeconds
        if ($process.HasExited -and $process.ExitCode -ne 0) {
            throw "起動直後に終了コード $($process.ExitCode) でクラッシュしました。"
        }
    } finally {
        if ($null -ne $process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit(3000) | Out-Null
        }
    }
}
