"""Parse the launcher and test fail-closed native opt-in without preparing or launching gameplay."""
from pathlib import Path
import base64
import subprocess

root = Path(__file__).resolve().parents[4]
launcher = root / 'experiments/lan/launch-ray-query-capture.ps1'
source = launcher.read_text()
assert '[switch]$NativeVertexCapture' in source
assert "if($NativeVertexCapture -and !$MaterialShader)" in source
assert source.index('if($NativeVertexCapture -and !$MaterialShader)') < source.index('New-Item')
assert "if($NativeVertexCapture -and !$proof.native_vertex_diagnostic)" in source
assert "if([bool]$prepared.native_vertex_capture -ne [bool]$NativeVertexCapture)" in source
assert '[switch]$Validation' in source
assert "if([bool]$prepared.validation -ne [bool]$Validation)" in source
assert 'khronos_validation.validate_sync = true' in source
assert "$settings.NX_VK_VALIDATION='1'" in source
assert '-AsHashtable' not in source
assert '.ArgumentList' not in source
for name in ('NX_RT_NATIVE_VERTEX_CAPTURE', 'NX_RT_NATIVE_MATERIALS'):
    assert "$settings.Remove('" + name + "')" in source
for name in ('NX_ASYNC_GPU', 'NX_PIPELINED', 'NX_SYNC_CHUNKS'):
    assert '$settings.' + name + "='0'" in source
for name, value in (('NX_DISABLE_DYNAMIC_RESOLUTION', '1'), ('NX_SP2_ULTRAWIDE', '0'), ('NX_MEM_LIMIT_GB', '10'), ('NX_MIN_FREE_GB', '2')):
    assert '$settings.' + name + "='" + value + "'" in source
script = r"""
$ErrorActionPreference='Stop'
$tokens=$null; $errors=$null
[System.Management.Automation.Language.Parser]::ParseFile('__PATH__',[ref]$tokens,[ref]$errors) | Out-Null
if($errors.Count){throw ($errors | Out-String)}
$rejected=$false
try { & '__PATH__' -NativeVertexCapture -PrepareOnly }
catch { if($_.Exception.Message -notlike '*requires one explicit MaterialShader*'){throw}; $rejected=$true }
if(!$rejected){throw 'Missing selector was admitted'}
'PASS: launcher syntax, default-off/compatibility guards and missing-selector rejection; no preparation/gameplay'
""".replace('__PATH__', str(launcher).replace("'", "''"))
encoded = base64.b64encode(script.encode('utf-16-le')).decode()
subprocess.run(['powershell.exe', '-NoProfile', '-EncodedCommand', encoded], check=True)
