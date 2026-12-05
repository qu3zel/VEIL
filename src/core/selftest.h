#pragma once

#include "core/common.h"

namespace veil {

// Runs comprehensive automated Phase 1 + Phase 2 verification suite.
// Returns 0 if all tests pass, non-zero otherwise.
int RunSelfTestSuite(HINSTANCE hInst);

} // namespace veil
