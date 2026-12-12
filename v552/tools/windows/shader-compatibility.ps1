function Write-ShaderCompatibilitySource {
    param([string]$Project, [string]$OutputDirectory)
    # Changes to input/windowing code must not invalidate prepared shaders.
    # Hash normalized source text for the native shader format, discovery,
    # capture, keying, reflection and compilation paths instead. External
    # compiler dependencies and game content are tracked by the launcher.
    $files=@(
        'runtime/src/nvn/nvn_shader_assets.cpp','runtime/src/nvn/nvn_shader_assets.h',
        'runtime/src/nvn/nvn_shader_compile.cpp','runtime/src/nvn/nvn_shader_compile.h',
        'runtime/src/nvn/nvn_shader_input_key.h',
        'runtime/src/nvn/nvn_shader_warmup.cpp','runtime/src/nvn/nvn_shader_warmup.h',
        'runtime/src/nvn/nvn_shaders.cpp','runtime/src/nvn/nvn_shaders.h',
        'runtime/include/nx/game.h','runtime/src/aoc_content.h',
        'runtime/src/recomp_paths.h'
    )
    $text=New-Object System.Text.StringBuilder
    [void]$text.Append("sp2-shader-compatibility-v1`n")
    foreach($relative in $files) {
        $content=[IO.File]::ReadAllText((Join-Path $Project $relative)).Replace("`r`n","`n")
        # This block only reads counters for logging; it cannot affect shader
        # output. Keep a diagnostic build compatible with the same shader code.
        if($relative -eq 'runtime/src/nvn/nvn_shaders.cpp') {
            # Thresholded timing logs only; no shader words, reflection, keys or output changes.
            $content=[regex]::Replace($content,'(?ms)^// NX_SLOW_LOAD_DIAGNOSTIC_BEGIN\n.*?^// NX_SLOW_LOAD_DIAGNOSTIC_END\n','')
            $content=[regex]::Replace($content,'(?ms)^// NX_MEMORY_REPORT_BEGIN\n.*?^// NX_MEMORY_REPORT_END\n','')
            # Indexed storage restores the same bytes/resources. Normalize only
            # its exact read block back to the original storage implementation.
            $content=[regex]::Replace($content,'(?ms)^// NX_SHADER_PACK_INCLUDE_BEGIN\n.*?^// NX_SHADER_PACK_INCLUDE_END\n','')
            $original="    bool loaded = read_whole(dir + hash + `".spv`", bytes);`n    const bool runtime_bundle = !loaded && read_compiled_shader(hash, bytes, runtime_resources);`n    loaded = loaded || runtime_bundle;`n"
            $content=[regex]::Replace($content,'(?ms)^// NX_SHADER_PACK_READ_BEGIN\n.*?^// NX_SHADER_PACK_READ_END\n',$original)
        }
        # Lossless CPU storage does not change the restored words or the disk
        # shader format. Its marked fields/helpers are tested byte-for-byte.
        if($relative -in @('runtime/src/nvn/nvn_shaders.cpp','runtime/src/nvn/nvn_shaders.h')) {
            $content=[regex]::Replace($content,'(?ms)^// NX_SHADER_STORAGE_BEGIN\n.*?^// NX_SHADER_STORAGE_END\n','')
        }
        [void]$text.Append($relative).Append("`n").Append($content).Append("`n")
    }
    $hash=[Security.Cryptography.SHA256]::Create()
    try {$digest=([BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::UTF8.GetBytes($text.ToString())))).Replace('-','').ToLowerInvariant()}
    finally {$hash.Dispose()}
    $path=Join-Path $OutputDirectory 'ShaderCompatibility.g.cs'
    $code='namespace Sp2Recomp.Launcher { public static class ShaderCompatibility { public const string Identity = "sp2-shaders-v1:'+ $digest +'"; } }'
    [IO.File]::WriteAllText($path,$code+[Environment]::NewLine,(New-Object Text.UTF8Encoding($false)))
    return $path
}
