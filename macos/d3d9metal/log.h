// The log and the counted "not implemented" report of libd3d9metal (plain C++, usable from the Objective-C++ files too).
#pragma once

namespace d3d9metal {

// To stderr and to ~/Library/Logs/pirates64/d3d9metal.log (PIRATES_D3D9METAL_LOG overrides the path).
void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));

// A method or a path that is not written yet: the first call logs its name, every call is counted, and
// DumpUnimplemented lists them with their counts, most called first (the device does when it is released).
void Unimplemented(const char* what);
void DumpUnimplemented();

// Feature census for the renderer work: with PIRATES_D3D9METAL_FEATURES set, Used counts the draws that use a
// fixed-function feature (listed with DumpUnimplemented). Cheap when the variable is unset.
bool FeatureCensus();
void Used(const char* format, ...) __attribute__((format(printf, 1, 2)));

}  // namespace d3d9metal
