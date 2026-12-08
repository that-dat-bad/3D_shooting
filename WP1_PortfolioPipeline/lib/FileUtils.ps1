function Assert-PathUnderAllowedRoot {
    param(
        [string]$Path,
        [string]$AllowedRoot
    )

    if ([string]::IsNullOrEmpty($Path) -or [string]::IsNullOrEmpty($AllowedRoot)) {
        throw "削除安全チェックに失敗しました: パスまたは許可ルートが空です。"
    }

    $normalizedPath = [System.IO.Path]::GetFullPath($Path).TrimEnd('\', '/')
    $normalizedRoot = [System.IO.Path]::GetFullPath($AllowedRoot).TrimEnd('\', '/')
    $rootPrefix = $normalizedRoot + [System.IO.Path]::DirectorySeparatorChar

    if (-not $normalizedPath.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "安全ガードにより処理を停止しました。許可されたルート配下ではありません: $normalizedPath (許可ルート: $normalizedRoot)"
    }
}

function Recreate-Directory {
    param(
        [string]$Path,
        [string]$AllowedRoot = $null
    )

    if (-not [string]::IsNullOrEmpty($AllowedRoot)) {
        Assert-PathUnderAllowedRoot -Path $Path -AllowedRoot $AllowedRoot
    }

    if (Test-Path -LiteralPath $Path) {
        Remove-Item -LiteralPath $Path -Recurse -Force
    }
    New-Item -Path $Path -ItemType Directory -Force | Out-Null
}

function Copy-ItemWithExclude {
    param(
        [string]$Source,
        [string]$Destination
    )

    if (Test-Path -LiteralPath $Source -PathType Leaf) {
        $destParent = Split-Path -Path $Destination -Parent
        if (-not [string]::IsNullOrEmpty($destParent) -and -not (Test-Path -LiteralPath $destParent)) {
            New-Item -Path $destParent -ItemType Directory -Force | Out-Null
        }
        Copy-Item -LiteralPath $Source -Destination $Destination -Force
        return
    }

    if (-not (Test-Path -LiteralPath $Destination)) {
        New-Item -Path $Destination -ItemType Directory -Force | Out-Null
    }

    $sourceNormalized = (Get-Item -LiteralPath $Source -Force).FullName.TrimEnd('\', '/')
    $sourceLen = $sourceNormalized.Length

    $items = @(Get-ChildItem -LiteralPath $sourceNormalized -Recurse -Force)
    foreach ($item in $items) {
        $relPath = $item.FullName.Substring($sourceLen).TrimStart('\', '/')
        if ([string]::IsNullOrEmpty($relPath)) { continue }

        $parts = $relPath -split '[\\/]'
        $exclude = $false
        foreach ($part in $parts) {
            if ($part -match '^\..*' `
                -or $part -ieq 'desktop.ini' `
                -or $part -ieq 'Thumbs.db' `
                -or $part -ieq '__MACOSX' `
                -or $part -ilike '*.pdb' `
                -or $part -ilike '*.log' `
                -or $part -ilike '*.tmp') {
                $exclude = $true
                break
            }
        }
        if ($exclude) { continue }

        $targetPath = Join-Path $Destination $relPath
        if ($item.PSIsContainer) {
            if (-not (Test-Path -LiteralPath $targetPath)) {
                New-Item -Path $targetPath -ItemType Directory -Force | Out-Null
            }
        } else {
            $parentDir = Split-Path -Path $targetPath -Parent
            if (-not (Test-Path -LiteralPath $parentDir)) {
                New-Item -Path $parentDir -ItemType Directory -Force | Out-Null
            }
            Copy-Item -LiteralPath $item.FullName -Destination $targetPath -Force
        }
    }
}

function Expand-AndFlattenArchive {
    param(
        [string]$ZipPath,
        [string]$TempExtractDir,
        [string]$DestinationDir,
        [string]$AllowedRoot = $null
    )

    if (-not (Test-Path -LiteralPath $ZipPath -PathType Leaf)) {
        throw "展開対象の ZIP ファイルが見つかりません: $ZipPath"
    }

    try {
        Recreate-Directory -Path $TempExtractDir -AllowedRoot $AllowedRoot
        Expand-Archive -LiteralPath $ZipPath -DestinationPath $TempExtractDir -Force

        $topEntries = @(Get-ChildItem -LiteralPath $TempExtractDir -Force | Where-Object { $_.Name -ne '__MACOSX' })
        $copyRoot = $TempExtractDir
        if ($topEntries.Count -eq 1 -and $topEntries[0].PSIsContainer) {
            $copyRoot = $topEntries[0].FullName
        }

        Recreate-Directory -Path $DestinationDir -AllowedRoot $AllowedRoot
        Copy-ItemWithExclude -Source $copyRoot -Destination $DestinationDir
    } finally {
        if (Test-Path -LiteralPath $TempExtractDir) {
            Remove-Item -LiteralPath $TempExtractDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}
