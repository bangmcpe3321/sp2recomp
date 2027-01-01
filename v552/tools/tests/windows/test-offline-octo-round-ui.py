"""Check production round formatting and its connection to observed mission state."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
SOURCE = r'''
#include <nx/offline_octo_round_ui.h>
#include <cassert>
#include <cstdio>
#include <cwchar>
#include <limits>
namespace nx { bool local_festival_enabled() { return false; } void log(const char*, ...) {} }
using Phase = nx::OfflineOctoRoundPhase;
using Event = nx::OfflineOctoRoundEvent;
int main() {
    wchar_t output[192];
    nx::OfflineOctoRoundSnapshot state{};
    assert(!nx::format_offline_octo_round(nullptr, 192, state));
    output[0] = L'x';
    assert(!nx::format_offline_octo_round(output, 0, state) && output[0] == L'x');
    assert(!nx::format_offline_octo_round(output, 192, state) && !output[0]);
    state.owner = 1;
    assert(!nx::format_offline_octo_round(output, 192, state));
    struct Case { Phase phase; int kind; const wchar_t* text; };
    for (const auto& item : {
        Case{Phase::Waiting, -1, L"Waiting for original mission start"},
        Case{Phase::Playing, -1, L"Playing original mission"},
        Case{Phase::ResultReady, 0, L"Failure result observed; save unverified"},
        Case{Phase::ResultReady, 1, L"Clear result observed; save unverified"},
        Case{Phase::ResultReady, 2, L"Goal result observed; save unverified"},
        Case{Phase::RetryPending, 0, L"Retry requested through original UI"},
        Case{Phase::Interrupted, -1, L"Interrupted; no completed result"}}) {
        state.phase = item.phase; state.result_kind = item.kind;
        state.attempt = std::numeric_limits<uint64_t>::max();
        const auto original = state;
        assert(nx::format_offline_octo_round(output, 192, state));
        assert(std::wcsstr(output, L"18446744073709551615"));
        assert(std::wcsstr(output, item.text));
        assert(state.owner == original.owner && state.attempt == original.attempt &&
               state.phase == original.phase && state.result_kind == original.result_kind);
        const size_t required = std::wcslen(output) + 1;
        for (size_t capacity = 1; capacity < required; ++capacity) {
            wchar_t small[192]; std::wmemset(small, L'#', 192);
            assert(!nx::format_offline_octo_round(small, capacity, state));
            assert(!small[0]);
            for (size_t index = 1; index < 192; ++index) assert(small[index] == L'#');
        }
        wchar_t exact[192]; std::wmemset(exact, L'#', 192);
        assert(nx::format_offline_octo_round(exact, required, state));
        assert(!std::wcscmp(exact, output) && exact[required] == L'#');
    }
    for (int invalid : {-1, 3, 100}) {
        state.phase = Phase::ResultReady; state.result_kind = invalid;
        assert(!nx::format_offline_octo_round(output, 192, state) && !output[0]);
    }
    state.phase = Phase::Playing;
    assert(nx::format_offline_octo_round(output, 192, state, L"Replay ARMED: finish once, then exit results"));
    assert(std::wcsstr(output, L"Replay ARMED"));
    wchar_t huge[256];std::wmemset(huge, L'x', 255);huge[255]=0;
    assert(!nx::format_offline_octo_round(output, 192, state, huge) && !output[0]);
    state.phase = static_cast<Phase>(99);
    assert(!nx::format_offline_octo_round(output, 192, state) && !output[0]);
    auto show = [&](const wchar_t* expected) {
        const auto snapshot = nx::offline_octo_round_snapshot();
        assert(nx::format_offline_octo_round(output, 192, snapshot));
        assert(std::wcsstr(output, expected));
    };
    nx::offline_octo_round_record(42, Event::Constructed); show(L"Waiting");
    nx::offline_octo_round_record(42, Event::Progress); show(L"attempt 1");
    nx::offline_octo_round_record(42, Event::ResultWritten, 1);
    show(L"Playing"); // A result callback alone is not a completed round.
    nx::offline_octo_round_record(42, Event::Goal); show(L"Clear result observed; save unverified");
    nx::offline_octo_round_record(42, Event::Constructed); show(L"attempt 0");
    nx::offline_octo_round_record(42, Event::Progress); show(L"attempt 2");
    nx::offline_octo_round_record(42, Event::Destroyed);
    assert(!nx::format_offline_octo_round(output, 192, nx::offline_octo_round_snapshot()));
    auto card = nx::offline_octo_round_scorecard();
    assert(!card.current.owner && card.score.clears == 1 && card.score.failures == 0);
    nx::OfflineOctoRounds rounds;
    assert(rounds.observe(100, Event::Constructed));
    assert(!rounds.observe(101, Event::Progress));
    assert(!rounds.observe(100, Event::Goal));
    assert(rounds.score().clears == 0 && rounds.score().failures == 0);
    for (unsigned i = 0; i < 1000; ++i) {
        assert(rounds.observe(100, Event::Progress));
        assert(rounds.observe(100, Event::Death));
        assert(rounds.observe(100, Event::Fall));
        assert(rounds.observe(100, Event::Respawn));
        assert(!rounds.observe(100, Event::Progress));
        assert(rounds.current().death_callbacks == 2 && rounds.current().respawn_callbacks == 1);
        const auto before = rounds.score();
        const bool clear = i % 2 == 0;
        const int kind = clear ? (i % 4 == 0 ? 1 : 2) : 0;
        assert(rounds.observe(100, Event::ResultWritten, kind));
        assert(rounds.score().clears == before.clears && rounds.score().failures == before.failures);
        assert(!rounds.observe(100, clear ? Event::GameOverMenu : Event::Goal));
        assert(rounds.observe(100, clear ? Event::Goal : Event::ContinueMenu));
        assert(!rounds.observe(100, Event::Goal));
        assert(!rounds.observe(100, Event::ContinueMenu));
        assert(!rounds.observe(100, Event::GameOverMenu));
        assert(!rounds.observe(100, Event::Death));
        assert(!rounds.observe(100, Event::Respawn));
        if (!clear) assert(rounds.observe(100, Event::RetryRequested));
        assert(rounds.score().clears == before.clears + clear);
        assert(rounds.score().failures == before.failures + !clear);
    }
    assert(rounds.history_size() == rounds.history_capacity);
    assert(rounds.score().clears == 500 && rounds.score().failures == 500);
    assert(rounds.observe(100, Event::Constructed));
    assert(rounds.observe(100, Event::Progress));
    assert(rounds.observe(100, Event::ResultWritten, 1));
    assert(rounds.observe(100, Event::Destroyed)); // Incomplete paired event never scores.
    assert(rounds.score().clears == 500 && rounds.score().failures == 500);
    nx::OfflineOctoRounds fresh;
    assert(fresh.score().clears == 0 && fresh.score().failures == 0);
    wchar_t large[384];
    state.phase = Phase::Playing;
    state.death_callbacks = state.respawn_callbacks = state.octo_kills = std::numeric_limits<uint32_t>::max();
    nx::OfflineOctoRoundScore totals{std::numeric_limits<uint64_t>::max(), std::numeric_limits<uint64_t>::max(), std::numeric_limits<uint64_t>::max()};
    assert(nx::format_offline_octo_round(large, 384, state,
        L"Replay ARMED: finish once, then exit results", &totals));
    assert(std::wcsstr(large, L"Session: 18446744073709551615 clear / 18446744073709551615 fail | 18446744073709551615 splat"));
    assert(std::wcsstr(large, L"Callbacks: 4294967295 death/fall / 4294967295 respawn | 4294967295 splat"));
    const size_t required = std::wcslen(large) + 1;
    for (size_t capacity = 1; capacity < required; ++capacity) {
        wchar_t small[384]; std::wmemset(small, L'#', 384);
        assert(!nx::format_offline_octo_round(small, capacity, state,
            L"Replay ARMED: finish once, then exit results", &totals));
        assert(!small[0]);
        for (size_t index = 1; index < 384; ++index) assert(small[index] == L'#');
    }
    using SeriesPhase=nx::OfflineOctoSeriesPhase;
    for(auto phase:{SeriesPhase::Idle,SeriesPhase::Playing,SeriesPhase::ReplayReady,
                   SeriesPhase::AwaitingStart,SeriesPhase::Complete,SeriesPhase::Stopped}){
        nx::OfflineOctoSeries series{5,4,phase};
        wchar_t full[512];
        assert(nx::format_offline_octo_round(full,512,state,
            L"Replay ARMED: finish once, then exit results",&totals,&series));
        assert(std::wcsstr(full,L"Arena series: 4 / 5 clear"));
        const size_t required=std::wcslen(full)+1;
        for(size_t capacity=1;capacity<required;++capacity){
            wchar_t small[512];std::wmemset(small,L'#',512);
            assert(!nx::format_offline_octo_round(small,capacity,state,
                L"Replay ARMED: finish once, then exit results",&totals,&series));
            assert(!small[0]);for(size_t i=1;i<512;++i)assert(small[i]==L'#');
        }
        wchar_t exact[512];std::wmemset(exact,L'#',512);
        assert(nx::format_offline_octo_round(exact,required,state,
            L"Replay ARMED: finish once, then exit results",&totals,&series));
        assert(!std::wcscmp(full,exact)&&exact[required]==L'#');
    }
    for(int kind:{0,1,2}){
        state.phase=Phase::ResultReady;state.result_kind=kind;
        state.save_state=nx::OfflineOctoSaveState::Requested;
        assert(nx::format_offline_octo_round(output,192,state)&&std::wcsstr(output,L"save unverified"));
        state.save_state=nx::OfflineOctoSaveState::Committed;
        assert(nx::format_offline_octo_round(output,192,state)&&std::wcsstr(output,L"save committed"));
        state.save_state=nx::OfflineOctoSaveState::Failed;
        assert(nx::format_offline_octo_round(output,192,state)&&std::wcsstr(output,L"save failed"));
    }
    std::puts("PASS round UI, bounded series/scorecard, 1000 duplicate-safe results and session reset");
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    platform = (ROOT / 'v552/runtime/src/platform_win.cpp').read_text(encoding='utf-8')
    assert 'nx::offline_octo_round_scorecard()' in platform
    assert 'nx::format_offline_octo_round(' in platform
    assert 'g_offline_round_visible ? 270 : 130' in platform
    assert 'nx::offline_octo_replay_label(state)' in platform
    assert 'g_fps_text[1024]' in platform
    assert '&scorecard.series' in platform
    temp = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
    with tempfile.TemporaryDirectory(prefix='sp2-round-ui-', dir=temp) as directory:
        directory = Path(directory)
        source, binary = directory / 'test.cpp', directory / 'test.exe'
        source.write_text(SOURCE, encoding='utf-8')
        command = ['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(source), '-o', wsl(binary)]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        environment = {key: value for key, value in os.environ.items()
                       if not key.startswith('NX_') and key != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(binary)], env=environment, check=True)


if __name__ == '__main__':
    main()
