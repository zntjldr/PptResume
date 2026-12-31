// compat.h — read-only check for Seewo classroom software running alongside.
#pragma once

#include <string>
#include <vector>

// Returns distinct process image names (e.g. "SeewoClassHelper.exe") of running
// processes that look like Seewo classroom / whiteboard software, matched by
// name only (seewo, classhelper, easinote, ...). Read-only process enumeration:
// no hooks, no injection, nothing is opened or modified.
std::vector<std::wstring> DetectSeewoProcesses();
