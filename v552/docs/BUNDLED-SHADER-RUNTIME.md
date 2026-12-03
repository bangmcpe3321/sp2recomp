# Bundled shader runtime

The shader translator is C# and still uses .NET internally. Releases can bundle
a private Windows x64 runtime so players do not need to install .NET 10.
This preserves the existing translator binaries and output format.

On the packaging PC, stage the compiler with:

```powershell
./tools/windows/bundle-shader-runtime.ps1 -CompilerDirectory <existing-tools> -OutputDirectory <new-tools>
```

The staging script copies only the base .NET 10 runtime, host, runtime licenses,
and the existing translator/validator dependencies. It excludes the SDK and
Windows Desktop runtime. `bundled-runtime.json` records the runtime version and
SHA-256 of every runtime file. Packaging verifies those hashes and requires the
bundle instead of silently publishing a compiler that requires system .NET.

Pass the staged directory as `-ShaderCompilerDirectory` to `package-release.ps1`.
The native compiler selects `tools/shader-compiler/runtime/dotnet.exe` before
checking system locations. If the bundle manifest exists but its host is missing,
it reports an incomplete bundle; it does not silently use system .NET.
Older installations without a bundle retain their system-host fallback.

The compatibility fingerprint includes the top-level runtime manifest stamp;
updating a runtime bundle can therefore trigger shader preparation.

Offline validation on 2026-12-04 used the actual native compiler backend and four
real captured shaders. With `ProgramFiles`, `ProgramW6432`, `DOTNET_ROOT`, and
`DOTNET_ROOT_X64` pointing to nonexistent paths and PATH excluding dotnet, the
private bundle built all four shaders. SPIR-V matched the system-runtime baseline
byte for byte. No gameplay was started. This is a sample check, not full shader
coverage or confirmation of the player's missing-runtime diagnosis.
