#pragma once

#include "../../game/guest.h"
#include "../../runtime/runtime.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace library_stories {

// Each address after the method is the return PC of a specific Library call.
// The same quest, condition and ownership queries also run in the field, shops,
// missions and battles. Those calls must always reach the original code.
struct Check {
    addr_t method, first, second = 0;

    bool accepts(addr_t caller) const {
        return caller == first || (second && caller == second);
    }
};

inline constexpr Check checks[] = {
    // Main story chapters (ordinary and grouped), movie conditions and stills.
    {GAME_PC(82739194), GAME_PC(8294d63c), GAME_PC(8294d6ec)}, // IsClearQuest
    {GAME_PC(82df90c4), GAME_PC(8294da2c), GAME_PC(82949090)}, // EvaluateCondition
    {GAME_PC(8294b87c), GAME_PC(82dc9264)}, // IsUnlockSecondStill
    {GAME_PC(8271e854), GAME_PC(82948e14)}, // IsReleasedMovie
    {GAME_PC(829cf124), GAME_PC(82949110)}, // IsUnlock

    // Character and event stories share the individual story reader.
    {GAME_PC(8294cc7c), GAME_PC(8294dbfc), GAME_PC(8294e1f8)}, // IsUnlockCharacter
    {GAME_PC(8294e858), GAME_PC(8294b834)}, // IsUnlockEvent
    {GAME_PC(82950360), GAME_PC(8294fc5c)}, // IsUnlockEventStory

    // Dark Memories and Recollections of Dusk each gate the tab and its entries.
    {GAME_PC(8294b95c), GAME_PC(828b8aa8), GAME_PC(82f366d4)}, // IsUnlockEndContentsLibrary
    {GAME_PC(8294e3b4), GAME_PC(8294e374)}, // IsUnlockEndCharacter
    {GAME_PC(82950484), GAME_PC(8294feb8)}, // IsUnlockEndStory
    {GAME_PC(8294b964), GAME_PC(828b8ab4), GAME_PC(82f366f8)}, // IsUnlockLimitContentLibrary
    {GAME_PC(8294e678), GAME_PC(8294b0f8), GAME_PC(82950108)}, // IsCompleteClearLevel

    // Anecdote pages, Hidden Stories, Lost Archives and stained glass.
    {GAME_PC(82724e58), GAME_PC(827250e4)}, // IsUnlockPanel
    {GAME_PC(82724a9c), GAME_PC(8272492c)}, // IsUnlockPanelPage
    {GAME_PC(82730c04), GAME_PC(8294be84)}, // IsPlayedSeasonId
    {GAME_PC(82879a14), GAME_PC(8294c2d4)}, // IsAcquiredCostume (report headings)
    {GAME_PC(8294788c), GAME_PC(82863738), GAME_PC(82dc70fc)}, // HasReport
    {GAME_PC(829f8920), GAME_PC(82f323cc)}, // HasCageMemory (tab)
    {GAME_PC(829475a4), GAME_PC(828b81e0), GAME_PC(829f88d8)}, // HasCageMemory (entries)
    {GAME_PC(82b51364), GAME_PC(82f32408)}, // HasStainedGlass
    {GAME_PC(82b511ac), GAME_PC(82f34dc8)}, // HasTargetStainedGlass
};

inline bool enabled(std::istream &settings) {
    std::string line;
    while (std::getline(settings, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "unlock_all_stories=on") return true;
    }
    return false;
}

inline void install() {
    if (!std::getenv("REINCOMP_LOCAL_STORIES")) return;
#ifdef _WIN32
    const auto root = _wgetenv(L"REINCOMP_PLAYER_DATA");
    const auto folder = "server";
#else
    const auto root = std::getenv("REINCOMP_PLAYER_DATA");
    const auto folder = "save";
#endif
    if (!root || !*root) return;
    std::ifstream settings(std::filesystem::path(root) / folder / "skip_startup.conf");
    if (!enabled(settings)) return;
    for (auto check : checks) {
        recomp::TryGuestInterceptor(check.method, [check](State &s) {
            if (!check.accepts(s.gpr.x30.qword)) return false;
            s.gpr.x0.qword = 1;
            return true;
        });
    }
}
} // namespace library_stories
