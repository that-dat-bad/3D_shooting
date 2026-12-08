function Find-MSBuildPath {
    $msbuildPath = $null
    $vswherePath = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"

    if (Test-Path -LiteralPath $vswherePath) {
        $oldEAP = $ErrorActionPreference
        try {
            $ErrorActionPreference = 'SilentlyContinue'
            $vsInstallPaths = @(& $vswherePath -latest -requires Microsoft.Component.MSBuild -property installationPath)
        } finally {
            $ErrorActionPreference = $oldEAP
        }

        $vsInstallPath = $vsInstallPaths | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | Select-Object -First 1
        if (-not [string]::IsNullOrEmpty($vsInstallPath)) {
            $candidate = Join-Path $vsInstallPath 'MSBuild\Current\Bin\MSBuild.exe'
            if (Test-Path -LiteralPath $candidate) {
                $msbuildPath = $candidate
            }
        }
    }

    if ($null -eq $msbuildPath -or -not (Test-Path -LiteralPath $msbuildPath)) {
        $defaultPaths = @(
            'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files\Microsoft Visual Studio\18\Professional\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files\Microsoft Visual Studio\18\Enterprise\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe',
            'C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\MSBuild\Current\Bin\MSBuild.exe'
        )
        foreach ($path in $defaultPaths) {
            if (Test-Path -LiteralPath $path) {
                $msbuildPath = $path
                break
            }
        }
    }

    if ($null -eq $msbuildPath -or -not (Test-Path -LiteralPath $msbuildPath)) {
        throw 'MSBuild.exe が見つかりませんでした。'
    }

    return $msbuildPath
}
