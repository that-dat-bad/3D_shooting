@{
    output = @{
        zip_name               = 'LE3B_17_TAKANAGA_DAIKI_WORK'
        generated_dir          = '.\Generated'
        project_folder_name    = 'ソースコード'
        executable_folder_name = '実行ファイル'
    }
    works = @(
        @{
            work_folder_name              = '01_25B_GE_CG'
            git_repository_url            = 'https://github.com/that-dat-bad/25B_GE_CG.git'
            project_msbuild_target_path   = '25B_GE_CG.sln'
            project_msbuild_configuration = 'Release'
            project_msbuild_platform      = 'x64'
            project_build_copy_list       = @(
                '..\generated\outputs\Release\25B_GE_CG.exe',
                '..\generated\outputs\Release\dxcompiler.dll',
                '..\generated\outputs\Release\dxil.dll',
                'assets',
                'Resources'
            )
            test_executable_name          = '25B_GE_CG.exe'
            require_smoke_test            = $true
            # Google Drive の資料 ID を使う場合はここに貼り付ける（lib/credentials.json 配置後に使用）
            google_drive_file_id          = ''
        }
    )
}
