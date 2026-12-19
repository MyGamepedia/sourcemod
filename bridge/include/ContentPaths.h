// Internal paths shared by the engine-specific core and sourcemod.logic.
#pragma once

#include <sm_platform.h>

namespace SourceMod {

class ContentPaths
{
public:
	bool Enabled() const;
	const char *SharedRoot() const;

#if defined PLATFORM_WINDOWS
	bool Initialize(const char *game, const void *address);
#endif

	// Input is always an absolute mod path, including for Path_SM. Normalize
	// before mapping (plugins commonly use addons/sourcemod/../../cfg/...).
	bool SharedPath(const char *local, char *out) const;

	// Preserve explicit paths and the original error on access failures.
	bool ResolveRead(char *path, bool code = false) const;

#if defined PLATFORM_WINDOWS
	bool PrepareDirectory(char *path) const;
#endif

	// Append and update modes must start with a private copy of shared data.
	bool PrepareWrite(char *local, bool preserve = false, bool createParents = true) const;

private:
#if defined PLATFORM_WINDOWS
	static bool Normalize(const char *path, char *out);
	bool IsLocal(const char *path) const;
	static bool Missing(const char *path);
#endif
	char game_[PLATFORM_MAX_PATH] = {};
	char shared_[PLATFORM_MAX_PATH] = {};
};

} // namespace SourceMod
