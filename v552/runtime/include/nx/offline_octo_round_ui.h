#pragma once
#include <nx/offline_octo_roster.h>
#include <nx/offline_octo_splatfest.h>
#include <nx/offline_octo_rounds.h>
#include <cwchar>

namespace nx {
// Presentation only: observed callback results are not claims of committed saves.
inline bool format_offline_octo_round(wchar_t* output, size_t capacity,
                                      const OfflineOctoRoundSnapshot& state,
                                      const wchar_t* replay = nullptr,
                                      const OfflineOctoRoundScore* score = nullptr,
                                      const OfflineOctoSeries* series = nullptr) {
    if (!output || !capacity) return false;
    output[0] = L'\0';
    if (!state.owner || state.phase == OfflineOctoRoundPhase::Unbound) return false;
    const wchar_t* description = nullptr;
    switch (state.phase) {
    case OfflineOctoRoundPhase::Waiting: description = L"Waiting for original mission start"; break;
    case OfflineOctoRoundPhase::Playing: description = L"Playing original mission"; break;
    case OfflineOctoRoundPhase::ResultReady: {
        if (state.result_kind < 0 || state.result_kind > 2) return false;
        const bool committed = state.save_state == OfflineOctoSaveState::Committed;
        const bool failed = state.save_state == OfflineOctoSaveState::Failed;
        description = state.result_kind == 0
            ? (committed ? L"Failure result observed; save committed"
               : failed  ? L"Failure result observed; save failed"
                         : L"Failure result observed; save unverified")
            : state.result_kind == 1
            ? (committed ? L"Clear result observed; save committed"
               : failed  ? L"Clear result observed; save failed"
                         : L"Clear result observed; save unverified")
            : (committed ? L"Goal result observed; save committed"
               : failed  ? L"Goal result observed; save failed"
                         : L"Goal result observed; save unverified");
        break;
    }
    case OfflineOctoRoundPhase::RetryPending: description = L"Retry requested through original UI"; break;
    case OfflineOctoRoundPhase::Interrupted: description = L"Interrupted; no completed result"; break;
    default: return false;
    }
    wchar_t totals[208]{};
    if (score) {
        const int count = std::swprintf(totals, std::size(totals),
            L"\nSession: %llu clear / %llu fail | %llu splat | %up\nCallbacks: %u death/fall / %u respawn | %u splat | %up",
            static_cast<unsigned long long>(score->clears),
            static_cast<unsigned long long>(score->failures),
            static_cast<unsigned long long>(score->kills),
            offline_octo_turf_points(score->turf_raw),
            state.death_callbacks, state.respawn_callbacks, state.octo_kills,
            offline_octo_turf_points(state.turf_raw));
        if (count < 0 || size_t(count) >= std::size(totals)) return false;
    }
    wchar_t selection[160]{};
    if (series) {
        const wchar_t* status = L"F6: select / F7: start while playing";
        switch (series->phase) {
        case OfflineOctoSeriesPhase::Playing: status = L"Series playing; F7: stop after this attempt"; break;
        case OfflineOctoSeriesPhase::ReplayReady: status = L"Series: exit results normally / F7: cancel"; break;
        case OfflineOctoSeriesPhase::AwaitingStart: status = L"Series: next intro queued / F7: stop series"; break;
        case OfflineOctoSeriesPhase::Complete: status = L"Series complete; no further replay"; break;
        case OfflineOctoSeriesPhase::Stopped: status = L"Series stopped; original mission flow retained"; break;
        default: break;
        }
        const int count = std::swprintf(selection, std::size(selection),
            L"\nArena series: %u / %u clear\n%ls", series->completed, series->target, status);
        if (count < 0 || size_t(count) >= std::size(selection)) return false;
    }
    const auto roster = offline_octo_roster_snapshot();
    const auto fest = offline_octo_splatfest_snapshot();
    wchar_t roster_line[80]{};
    const int roster_count = std::swprintf(roster_line, std::size(roster_line),
        L"\nRoster: %uv%u (F2:%ls | F1:%ls)",
        static_cast<unsigned>(roster.alpha_slots),
        static_cast<unsigned>(roster.bravo_slots),
        roster.balanced_enabled ? L"4v4" : L"1vN",
        fest.match_enabled ? L"Fest" : L"Day");
    if (roster_count < 0 || size_t(roster_count) >= std::size(roster_line)) {
        output[0] = L'\0';
        return false;
    }
    wchar_t text[512];
    const int count = std::swprintf(text, sizeof text / sizeof *text, L"Offline Octolings | attempt %llu\n%ls%ls%ls%ls%ls%ls",
        static_cast<unsigned long long>(state.attempt), description, totals, replay ? L"\n" : L"", replay ? replay : L"", selection, roster_line);
    if (count < 0 || size_t(count) >= sizeof text / sizeof *text || size_t(count) >= capacity) {
        output[0] = L'\0';
        return false;
    }
    std::wmemcpy(output, text, size_t(count) + 1);
    return true;
}
}
