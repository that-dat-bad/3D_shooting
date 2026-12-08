function Resolve-ConfigPath {
    param(
        [string]$Path,
        [string]$RootPath
    )

    if ([string]::IsNullOrEmpty($Path)) {
        return $null
    }

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $RootPath $Path))
}

function Assert-Config {
    param(
        [hashtable]$Config,
        [string]$RootPath
    )

    if ($null -eq $Config) {
        throw "config.psd1 が読み込めませんでした。"
    }

    if ($null -eq $Config.output) {
        throw "config.psd1 内に output がありません。"
    }

    foreach ($field in @('zip_name', 'generated_dir')) {
        if ([string]::IsNullOrEmpty($Config.output.$field)) {
            throw "output の必須項目 $field が不足しています。"
        }
    }

    $works = @($Config.works)
    if ($null -eq $Config.works -or $works.Count -eq 0) {
        throw "config.psd1 内の works が空です。提出漏れを防ぐため、1件以上の作品を設定してください。"
    }

    $seenWorkNames = @{}
    foreach ($work in $works) {
        if ([string]::IsNullOrEmpty($work.work_folder_name)) {
            throw "作品フォルダ名 (work_folder_name) が不足しています。"
        }

        if ($seenWorkNames.ContainsKey($work.work_folder_name)) {
            throw "作品フォルダ名 '$($work.work_folder_name)' が重複しています。"
        }
        $seenWorkNames[$work.work_folder_name] = $true

        $hasGit = -not [string]::IsNullOrEmpty($work.git_repository_url)
        $hasLocal = -not [string]::IsNullOrEmpty($work.local_source_path)
        $sourceCount = [int]$hasGit + [int]$hasLocal

        if ($sourceCount -eq 0) {
            throw "作品 '$($work.work_folder_name)' の取得元を指定してください。(git_repository_url または local_source_path)"
        }
        if ($sourceCount -gt 1) {
            throw "作品 '$($work.work_folder_name)' では Git とローカルパスはどちらか一方だけ指定してください。"
        }

        if ($hasLocal) {
            $resolvedLocal = Resolve-ConfigPath -Path $work.local_source_path -RootPath $RootPath
            if (-not (Test-Path -LiteralPath $resolvedLocal)) {
                throw "作品 '$($work.work_folder_name)' の local_source_path が存在しません: $resolvedLocal"
            }
        }

        if (-not [string]::IsNullOrEmpty($work.local_executable_path)) {
            $resolvedExec = Resolve-ConfigPath -Path $work.local_executable_path -RootPath $RootPath
            if (-not (Test-Path -LiteralPath $resolvedExec)) {
                throw "作品 '$($work.work_folder_name)' の local_executable_path が存在しません: $resolvedExec"
            }
        }
    }
}
