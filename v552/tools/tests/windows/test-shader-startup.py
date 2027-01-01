"""Exercise the actual helper CLI with a synthetic native child, never gameplay."""
from pathlib import Path
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

launcher = Path(sys.argv[1]).resolve()
root = Path(tempfile.mkdtemp(prefix="sp2-shader-startup-"))
helper = root / "sp2recomp-helper.exe"
shutil.copy2(launcher, helper)
compiler = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
subprocess.run([str(compiler), "/nologo", "/target:exe", "/platform:x64",
                "/reference:System.Windows.Forms.dll", "/reference:System.Drawing.dll",
                "/out:" + str(root / "sp2-v552.exe"),
                str(Path(__file__).with_name("ShaderLaunchFixture.cs"))], check=True)
tools = root / "tools/shader-compiler"
tools.mkdir(parents=True)
(tools / "fixture-identity.txt").write_text("synthetic compiler", encoding="utf-8")
build = "592c7051a4e620563d0296096d8f0ac500000000000000000000000000000000"
images = {"main": b"synthetic main image", "sdk": b"synthetic sdk image"}
manifest = {k: {"build_id": build, "image_sha256": hashlib.sha256(v).hexdigest(),
                "image_size": len(v)} for k, v in images.items()}
manifest_path = root / "modules.json"
manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
checks = 0


def check(ok, message):
    global checks
    checks += 1
    assert ok, message


def data_for(name):
    data = root / name
    content_name = "content-" + "1" * 32
    content = data / "game" / content_name
    (content / "extract/romfs").mkdir(parents=True)
    (content / "extract/romfs/fixture.szs").write_bytes(b"synthetic asset")
    (content / "analysis").mkdir()
    for k, v in images.items():
        (content / "analysis" / (k + ".bin")).write_bytes(v)
    ns = "http://schemas.datacontract.org/2004/07/Sp2Recomp.Launcher"
    state = ET.Element("{" + ns + "}SetupState")
    values = {"Content": content_name, "Extras": "", "Manifest": hashlib.sha256(manifest_path.read_bytes()).hexdigest(),
              "Source": "fixture", "Version": "1"}
    for k, v in values.items():
        ET.SubElement(state, "{" + ns + "}" + k).text = v
    ET.ElementTree(state).write(data / "ready.xml", encoding="utf-8", xml_declaration=True)
    return data, content


def run(data, mode="--play", prep_exit=0, expected=0, options=()):
    # This child is a tiny synthetic executable. Exercise the real CLI without
    # requiring gameplay's 5 GiB headroom on the test host. Keep explicitly
    # selected low-memory/floor cases intact; never change the installed helper.
    if not any(v.startswith("--free-ram-floor=") or v=="--memory-profile=low" for v in options):
        options=(*options,"--free-ram-floor=0")
    env = os.environ.copy()
    env["SP2_LAUNCH_PROGRESS"] = "0"
    env["SP2_FIXTURE_PREP_EXIT"] = str(prep_exit)
    env["NX_SHADER_PACK_PATH"] = "stale-inherited-path"
    p = subprocess.run([str(helper), mode, "--data=" + str(data), *options], env=env,
                       capture_output=True, text=True, encoding="utf-8", timeout=30)
    check(p.returncode == expected, f"{mode}: {p.returncode}: {p.stdout} {p.stderr}")
    return p.stdout + p.stderr


def order(data):
    p = data / "order.log"
    return p.read_text().splitlines() if p.exists() else []


data, content = data_for("complete")
run(data)
check(order(data) == ["precompile", "game"], "Game started before precompilation")
progress = (data / "logs/launch-progress.log").read_text()
check("Verifying shader cache" in progress and "Starting the game" in progress,
      "Cache indexing/startup progress missing")
check(progress.index("Verifying shader cache") < progress.index("Starting the game"),
      "Game startup was reported before cache verification")
receipt = data / "cache/spirv/launcher-preparation-v1.xml"
check(receipt.exists(), "Complete preparation receipt missing")
pack = data / "cache/spirv/prepared-v1.pack"
check(pack.exists() and pack.read_bytes()[:8] == b"SP2PACK1", "Prepared shader pack missing")
pack_stamp = (pack.stat().st_size, pack.stat().st_mtime_ns)
previous = order(data)
run(data, "--pack-shaders-only")
check(order(data) == previous, "Cache consolidation launched gameplay or recompiled shaders")
check((pack.stat().st_size, pack.stat().st_mtime_ns) == pack_stamp, "Current shader pack was rebuilt")
run(data)
check(order(data) == ["precompile", "game", "game"], "Current cache compiled again")
# A valid PE overlay changes native binary bytes, length and timestamp, as an
# input/window update does; it must not change shader compatibility.
native = root / "sp2-v552.exe"
native.write_bytes(native.read_bytes() + b"input-only executable update")
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Input-only native update invalidated shaders")
# Prove the quick path does not enumerate or open stage files, even after that update.
runtime_cache = data / "cache/spirv/runtime"
runtime_cache.rename(runtime_cache.with_name("runtime-held"))
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Repeat Play scanned shader entries")
runtime_cache.with_name("runtime-held").rename(runtime_cache)
(content / "extract/romfs/fixture.szs").write_bytes(b"changed synthetic asset")
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Normal Play performed a full asset scan")
run(data, "--verify-shaders")
check(order(data)[-1:] == ["precompile"], "Manual verification launched gameplay")
spv = data / "cache/spirv/runtime/0011223344556677/0011223344556677.spv"
spv.write_bytes(b"x" * 20)
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Normal Play opened individual shader files")
run(data, "--verify-shaders")
check(spv.read_bytes()[:4] == bytes([3, 2, 35, 7]), "Manual verification did not repair fixture cache")
(tools / "fixture-identity.txt").write_text("changed compiler", encoding="utf-8")
run(data)
check(order(data)[-2:] == ["precompile", "game"], "Compiler change did not prepare first")
history = data / "cache/shader-history"
check(len(list(history.iterdir())) == 1, "Incompatible compiler cache was not preserved")
check((data / "preparation-mode.log").read_text().splitlines()[-1] == "verify", "Compiler change did not request validation")
# Change only the helper's embedded shader identity, preserving a runnable PE.
helper_bytes = helper.read_bytes()
prefix = "sp2-shaders-v1:".encode("utf-16-le")
offset = helper_bytes.index(prefix) + len(prefix)
identity = helper_bytes[offset:offset+128]
check(len(identity.decode("utf-16-le")) == 64, "Embedded shader identity missing")
replacement = ("0" if identity != ("0" * 64).encode("utf-16-le") else "1") * 64
helper.write_bytes(helper_bytes[:offset] + replacement.encode("utf-16-le") + helper_bytes[offset+128:])
run(data)
check(order(data)[-2:] == ["precompile", "game"], "Shader compatibility change did not prepare first")
check(len(list(history.iterdir())) == 2, "Previous shader-identity cache was not preserved")
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Unchanged shader identity checked again")
# Deleting the quick marker must not allow adoption of a known incompatible index.
quick_marker = data / "cache/spirv/launcher-quick-v1.xml"
quick_marker.rename(quick_marker.with_suffix(".changed-identity"))
helper.write_bytes(helper_bytes)
run(data)
check(order(data)[-2:] == ["precompile", "game"], "Shader identity rollback reused incompatible cache")
check(len(list(history.iterdir())) == 3, "Index compatibility was lost without the quick marker")
env = dict(line.split("=", 1) for line in (data / "environment.txt").read_text().splitlines())
check(env["NX_DATA_ROOT"] == str(content), "Preparation/game data roots differ")
check(env["NX_SHADER_COMPILER_ROOT"] == str(tools), "Compiler path differs")
check(env["NX_DISABLE_DYNAMIC_RESOLUTION"] == "1" and env["NX_SP2_ULTRAWIDE"] == "0", "Display defaults changed")
check(env["NX_MEM_LIMIT_GB"] == "10" and env["NX_LOG"] == str(data / "logs/game.log"), "Guard or restored log changed")
check(env["NX_SHADER_PREPARATION_PROGRESS"] == "" and env["NX_SHADER_PREPARATION_CANCEL"] == "",
      "Compiler progress/cancellation flags leaked into gameplay")
check(env["NX_SHADER_VERIFY"] == "", "Manual verification flag leaked into gameplay")
check(env["NX_SHADER_PACK_PATH"] == str(data / "cache/spirv/prepared-v1.pack"),
      "Current indexed cache was not passed to gameplay")

# Completed indexes from older builds are adopted once without a file-by-file
# check. A present invalid marker (canceled/partial preparation) must not adopt.
quick = data / "cache/spirv/launcher-quick-v1.xml"
quick.rename(quick.with_suffix(".previous"))
previous = order(data)
run(data)
check(order(data) == previous + ["game"], "Existing completed index was not adopted")
check(quick.exists(), "Quick completion marker missing")
previous = order(data)
receipt = data / "cache/spirv/launcher-preparation-v1.xml"
receipt.rename(receipt.with_suffix(".previous"))
run(data)
check(order(data) == previous + ["precompile", "game"], "Missing completion index did not prepare first")
data, _ = data_for("manual")
run(data, "--compile-shaders-only")
check(order(data) == ["precompile"], "Manual preparation started gameplay")
run(data)
check(order(data) == ["precompile", "game"], "Play did not reuse manual preparation")
run(data, "--verify-shaders")
check(order(data) == ["precompile", "game", "precompile"], "Verify/Repair did not run explicitly without gameplay")
run(data)
check(order(data)[-1:] == ["game"], "Verified cache not reused by Play")
for code, name, error in [(3, "canceled", "canceled"), (1, "failed", "failed")]:
    data, _ = data_for(name)
    text = run(data, prep_exit=code, expected=1)
    check(order(data) == ["precompile"], f"{name}: game started")
    check(not (data / "cache/spirv/launcher-preparation-v1.xml").exists(), f"{name}: marked complete")
    check(error in text, f"{name}: missing explanation")

data, _ = data_for("verify-canceled")
run(data)
run(data, "--verify-shaders", prep_exit=3, expected=1)
previous = order(data)
run(data)
check(order(data) == previous + ["precompile", "game"], "Canceled verification trusted the old index")
data, _ = data_for("partial")
run(data, prep_exit=2)
check(order(data) == ["precompile", "game"], "Partial result lost first-use fallback")
check(not (data / "cache/spirv/launcher-preparation-v1.xml").exists(), "Partial result marked complete")
partial_env = dict(line.split("=", 1) for line in (data / "environment.txt").read_text().splitlines())
check(partial_env["NX_SHADER_PACK_PATH"] == "", "Partial preparation inherited an unverified pack")
run(data, prep_exit=2)
check(order(data) == ["precompile", "game", "precompile", "game"], "Partial result was not retried")
data, _ = data_for("integration")
run(data, "--integration-check")
check(order(data) == [], "Read-only integration check launched a child")
run(data, "--pack-shaders-only", expected=1)
check(order(data) == [], "Pack-only maintenance launched compilation or gameplay")
data, _ = data_for("memory-options")
run(data)
before = order(data)
run(data, options=("--memory-profile=low",))
check(order(data) == before + ["game"], "Memory preset invalidated prepared shaders")
values = dict(line.split("=", 1) for line in (data / "memory-environment.txt").read_text().splitlines())
for key, value in {"NX_MIN_FREE_GB":"1", "NX_MEM_LIMIT_GB":"10", "NX_IMAGE_RESIDENT_MB":"768", "NX_KEEP_LISTS_MB":"64", "NX_SHADER_MODULE_CAP":"128", "NX_SHADER_WORKERS":"2"}.items():
    check(values[key] == value, "Low memory setting not forwarded: " + key)
run(data, options=("--memory-profile=low", "--free-ram-floor=0"))
check("NX_MIN_FREE_GB=0" in (data / "memory-environment.txt").read_text(), "Off floor not forwarded")
run(data, options=("--memory-profile=low", "--free-ram-floor=2"))
check("NX_MIN_FREE_GB=2" in (data / "memory-environment.txt").read_text(), "Explicit floor ignored")
run(data, options=("--memory-profile=invalid",), expected=1)
run(data, options=("--free-ram-floor=-1",), expected=1)
before = order(data)
run(data, options=("--memory-report=1", "--language=ja"))
check(order(data) == before + ["game"], "Diagnostics or language invalidated prepared shaders")
values = (data / "memory-environment.txt").read_text()
check("NX_MEMORY_REPORT=1" in values and "NX_LANGUAGE=ja" in values, "Memory report/language not forwarded")
run(data)
check("NX_MEMORY_REPORT=0" in (data / "memory-environment.txt").read_text(), "Memory diagnostics enabled by default")
run(data, options=("--memory-report=invalid",), expected=1)
data, _ = data_for("missing-setup-record")
(data / "ready.xml").unlink()
text = run(data, expected=1)
check("ready.xml" in text and order(data) == [], "Missing setup record did not fail before child launch")
check("ready.xml" in (data / "logs/startup-error.log").read_text(), "Early failure was not saved")
check("Startup failed" in (data / "logs/launch-progress.log").read_text(), "Report still ends at Checking game files")
data, content = data_for("bad-prepared-image")
(content / "analysis/main.bin").write_bytes(b"bad")
text = run(data, expected=1)
check("main.bin size or hash" in text and order(data) == [], "Bad image was not identified before precompilation")
check("main.bin size or hash" in (data / "logs/startup-error.log").read_text(), "Bad-image reason was lost")
data, _ = data_for("skipped-easy-setup")
env = os.environ.copy()
env["RECOMPLAUNCHER_DATA"] = str(data)
env["SP2_LAUNCH_PROGRESS"] = "0"
p = subprocess.run([str(helper)], env=env, capture_output=True, text=True, encoding="utf-8", timeout=10)
check(p.returncode == 1 and "Complete Easy Setup" in p.stderr, "No-argument launch did not explain Easy Setup")
check(order(data) == [], "Skipped setup launched a compiler or game child")
check(not (data / "launcher/settings.xml").exists(), "Legacy launcher preferences were initialized")
check("Complete Easy Setup" in (data / "logs/startup-error.log").read_text(), "Skipped setup error was not saved")
run(data, mode="--render-preview", expected=1)
check(order(data) == [], "Legacy UI argument reached a launcher window")
data, _ = data_for("fsr-and-aspect")
run(data)
before = order(data)
values = (data / "memory-environment.txt").read_text()
check("NX_FSR=0" in values and "NX_PRESENT_ASPECT=16:9" in values, "Default scaling/aspect incorrect")
run(data, options=("--fsr=1", "--render-resolution=720"))
check(order(data) == before + ["game"], "FSR/render size invalidated shader preparation")
values = (data / "memory-environment.txt").read_text()
check("NX_FSR=1" in values and "NX_SP2_RENDER_HEIGHT=\n" in values, "Saved experimental resolution override was not removed")
check("NX_DISABLE_DYNAMIC_RESOLUTION=1" in values, "FSR changed dynamic resolution default")
os.environ["NX_SP2_RENDER_HEIGHT"]="720"
for stale_height in ("720", "900", "1080"):
    before = order(data)
    output=run(data, options=("--fsr=1", "--render-resolution="+stale_height))
    check("using the game's original dimensions" in output, "Ignored resolution option had no explanation")
    values=(data / "memory-environment.txt").read_text()
    check("NX_SP2_RENDER_HEIGHT=\n" in values, "Inherited render-size override reached the game")
    check(order(data)==before+["game"], "Removing stale resolution choice rebuilt shaders")
del os.environ["NX_SP2_RENDER_HEIGHT"]
run(data, options=("--ultrawide=1", "--fsr=1", "--render-resolution=900"))
check("NX_PRESENT_ASPECT=43:18" in (data / "memory-environment.txt").read_text(), "Ultrawide presentation aspect lost")
run(data, options=("--render-resolution=invalid",), expected=1)
run(data, options=("--fsr=invalid",), expected=1)
data, _=data_for("graphics-and-timing")
run(data)
def environment():
    return dict(line.split("=",1) for line in (data/"memory-environment.txt").read_text().splitlines())
values=environment()
check(values['NX_SP2_RES_2580']=='1' and values['NX_SP2_LOD_MOD']=='1','Enhanced default changed')
check(values['NX_FRAME_SAMPLE_LIMIT']=='16384' and values['NX_CPU_REPLAY_PROFILE']=='0','Timing default is not bounded/lightweight')
check(values['NX_FRAME_CSV']==str(data/'logs/performance-frames.csv'),'Recording escaped the data logs folder')
check(values['NX_GPU_PROFILE']=='' and values['NX_RENDER_STATS']=='','Timing enabled intrusive GPU/verbose profiling')
before=order(data)
os.environ['NX_SP2_RES_2580']='1';os.environ['NX_SP2_LOD_MOD']='1';os.environ['NX_FRAME_CSV']='stale.csv';os.environ['NX_CPU_REPLAY_PROFILE']='1'
run(data,options=("--graphics-preset=performance","--renderer-profile=off"))
values=environment()
check(values['NX_SP2_RES_2580']=='0' and values['NX_SP2_LOD_MOD']=='0','Performance did not disable both forced mods')
check(values['NX_FRAME_CSV']=='' and values['NX_FRAME_SAMPLE_LIMIT']=='' and values['NX_CPU_REPLAY_PROFILE']=='0','Off inherited stale recording settings')
check(values['NX_DISABLE_DYNAMIC_RESOLUTION']=='1' and values['NX_PRESENT_ASPECT']=='16:9','Preset changed dynamic resolution/aspect')
check(order(data)==before+['game'],'Preset/recording change rebuilt prepared shaders')
for key in ('NX_SP2_RES_2580','NX_SP2_LOD_MOD','NX_FRAME_CSV','NX_CPU_REPLAY_PROFILE'):del os.environ[key]
run(data,options=("--graphics-preset=performance","--renderer-profile=detailed","--ultrawide=1","--fsr=1"))
values=environment()
check(values['NX_CPU_REPLAY_PROFILE']=='1' and values['NX_FRAME_CSV']!='','Detailed recording not enabled')
check(values['NX_PRESENT_ASPECT']=='43:18' and values['NX_FSR']=='1' and values['NX_SP2_RES_2580']=='0','Preset overrode separate display settings')
capture=data/'logs/performance-frames.csv';capture.write_text('previous run')
run(data,mode='--integration-check')
check(capture.read_text()=='previous run','Read-only integration check rotated a capture')
run(data)
check(not capture.exists() and Path(str(capture)+'.prev').read_text()=='previous run','Previous capture not preserved before gameplay')
run(data,options=("--graphics-preset=invalid",),expected=1)
run(data,options=("--renderer-profile=invalid",),expected=1)
# Coherent game-native 720p profile; preserve display size, timing, guards and cache.
data, _ = data_for("native-handheld-profile")
run(data)
values = environment()
check(values['NX_HANDHELD']=='' and values['NX_SP2_RES_2580']=='1', 'Native rendering defaults changed')
check(values['NX_TEMPORAL_AUDIT_PATH']=='', 'Temporal research capture enabled by default')
previous=order(data)
pack=data/'cache/spirv/prepared-v1.pack'; pack_stamp=pack.stat().st_mtime_ns
run(data,options=("--render-mode=handheld","--fsr=1","--temporal-audit=1"))
values=environment()
check(values['NX_HANDHELD']=='1' and values['NX_SP2_RES_2580']=='0', 'Handheld profile retained conflicting docked width patch')
check(values['NX_SP2_LOD_MOD']=='1' and values['NX_FSR']=='1', 'Handheld mode changed independent filtering/upscaling choices')
check(values['NX_RENDER_RES']=='' and values['NX_SP2_RENDER_HEIGHT']=='', 'Handheld mode used an isolated dimension override')
check(values['NX_DISABLE_DYNAMIC_RESOLUTION']=='1' and values['NX_PRESENT_ASPECT']=='16:9', 'Handheld mode changed timing/display defaults')
check(values['NX_MEM_LIMIT_GB']=='10' and values['NX_MIN_FREE_GB']=='0', 'Handheld mode changed explicitly selected memory guards')
check(values['NX_TEMPORAL_AUDIT_PATH']==str(data/'logs/temporal-inputs.csv'), 'Research capture escaped portable logs')
check(order(data)==previous+['game'] and pack.stat().st_mtime_ns==pack_stamp, 'Render profile rebuilt prepared shaders/pack')
capture=data/'logs/temporal-inputs.csv';capture.write_text('previous inventory')
run(data,mode='--integration-check',options=("--temporal-audit=1",))
check(capture.read_text()=='previous inventory', 'Integration check rotated the research inventory')
run(data,options=("--temporal-audit=1",))
check(not capture.exists() and Path(str(capture)+'.prev').read_text()=='previous inventory', 'Research inventory was not preserved at next gameplay launch')
os.environ['NX_HANDHELD']='1';os.environ['NX_RENDER_RES']='320x180';os.environ['NX_TEMPORAL_AUDIT_PATH']='stale'
run(data,options=("--render-mode=native",))
values=environment()
check(values['NX_HANDHELD']=='' and values['NX_RENDER_RES']=='' and values['NX_TEMPORAL_AUDIT_PATH']=='', 'Native profile inherited stale diagnostic mode')
for key in ('NX_HANDHELD','NX_RENDER_RES','NX_TEMPORAL_AUDIT_PATH'):del os.environ[key]
run(data,options=("--render-mode=invalid",),expected=1)
run(data,options=("--temporal-audit=invalid",),expected=1)
# Descriptor research must remain explicit, inherit no stale mode and reuse cache.
data, _ = data_for("descriptor-input-validation")
os.environ['NX_DESCRIPTOR_INPUT_MEMO']='validate'
run(data)
check(environment()['NX_DESCRIPTOR_INPUT_MEMO']=='', 'Descriptor research inherited into default play')
previous=order(data)
pack=data/'cache/spirv/prepared-v1.pack'; pack_stamp=pack.stat().st_mtime_ns
run(data,options=("--descriptor-memo=validate",))
check(environment()['NX_DESCRIPTOR_INPUT_MEMO']=='validate', 'Explicit descriptor validation missing')
check(order(data)==previous+['game'] and pack.stat().st_mtime_ns==pack_stamp, 'Descriptor research rebuilt compatible shaders/pack')
run(data,options=("--descriptor-memo=off",))
check(environment()['NX_DESCRIPTOR_INPUT_MEMO']=='', 'Descriptor validation could not be disabled')
run(data,options=("--descriptor-memo=reuse",),expected=1)
del os.environ['NX_DESCRIPTOR_INPUT_MEMO']
# Tutorial skipping is opt-in, cannot inherit an old shell override, and does
# not change shader compatibility or the existing prepared-cache receipt.
data, _ = data_for("tutorial-option")
os.environ['NX_SKIP_TUTORIAL']='1'
run(data)
check(environment()['NX_SKIP_TUTORIAL']=='0', 'Default tutorial skip inherited from environment')
pack=data/'cache/spirv/prepared-v1.pack';stamp=pack.stat().st_mtime_ns
previous=order(data)
run(data,options=("--skip-tutorial=1",))
check(environment()['NX_SKIP_TUTORIAL']=='1', 'Explicit tutorial skip was not forwarded')
check(order(data)==previous+['game'] and pack.stat().st_mtime_ns==stamp, 'Tutorial option invalidated shader preparation')
run(data,options=("--skip-tutorial=0",))
check(environment()['NX_SKIP_TUTORIAL']=='0', 'Tutorial skip could not be disabled')
run(data,options=("--skip-tutorial=invalid",),expected=1)
del os.environ['NX_SKIP_TUTORIAL']
os.environ['NX_DISCORD_PRESENCE']='1'
run(data)
check(environment()['NX_DISCORD_PRESENCE']=='0', 'Discord presence inherited an enabled default')
previous=order(data);stamp=pack.stat().st_mtime_ns
run(data,options=("--discord-presence=1","--discord-client-id=123456789012345678"))
check(environment()['NX_DISCORD_PRESENCE']=='1' and environment()['NX_DISCORD_CLIENT_ID']=='123456789012345678', 'Discord options were not forwarded')
check(order(data)==previous+['game'] and pack.stat().st_mtime_ns==stamp,'Discord options invalidated shaders')
for invalid in ('abc','0','123456789012345678901','18446744073709551616'):
    run(data,options=("--discord-client-id="+invalid,),expected=1)
run(data,options=("--discord-presence=invalid",),expected=1)
os.environ['NX_DISCORD_CLIENT_ID']='123456789012345679'
run(data,options=("--discord-presence=1",))
check(environment()['NX_DISCORD_CLIENT_ID']==os.environ['NX_DISCORD_CLIENT_ID'],'Public Discord ID environment override lost')
del os.environ['NX_DISCORD_PRESENCE'];del os.environ['NX_DISCORD_CLIENT_ID']
report = {"checks": checks, "result": "PASS", "gameplay_started": False, "evidence": str(root)}
(root / "results.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
print(json.dumps(report, indent=2))
