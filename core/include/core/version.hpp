// Single source of truth for the product version. Surfaces in: LocalBackend
// info() (and thus /api/info), the CLI's --version, and release tags.
// manifest.json and the Android versionName mirror it — update together.
#pragma once

namespace core {

inline constexpr const char* kVersion = "0.5.0";

} // namespace core
