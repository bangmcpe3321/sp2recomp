// USA v5.5.2 development tutorial goal bypass. Not a v1.0.0 address patch.
#pragma once

#include <cstdint>
#include <string>

namespace nx {

enum class TutorialPhase { Aim, Shot, Move };

// Opt-in only: NX_SKIP_TUTORIAL=1. Backup failure disables it for this launch.
bool tutorial_skip_enabled();
// Called before guest startup. A verified save backup is required before any
// goal can be changed, including when the EXE is opened without the launcher.
// Failure leaves saves untouched by this helper and allows normal guest startup.
void tutorial_skip_prepare(const std::string& data_root);
// Called once per update, before the game's own goal check. Only the verified
// actor goal byte may be changed; preparation must have succeeded first.
void tutorial_skip_tick(TutorialPhase phase, uint64_t owner, uint64_t actor);

}  // namespace nx
