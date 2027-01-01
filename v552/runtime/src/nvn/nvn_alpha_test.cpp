#include "nvn_alpha_test.h"
// Same graphics-lock ownership and process lifetime as replay::g_state. Kept
// separately to preserve the established State layout used by renderer objects.
namespace nx::nvn::replay {float g_alpha_ref=0;}
