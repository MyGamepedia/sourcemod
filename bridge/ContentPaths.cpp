#include "include/ContentPaths.h"
#include <stdio.h>
#include <string.h>

namespace SourceMod {

bool ContentPaths::Enabled() const
{
	return shared_[0] != '\0';
}

const char *ContentPaths::SharedRoot() const
{
	return shared_;
}

#if defined PLATFORM_WINDOWS
bool ContentPaths::Initialize(const char *game, const void *address)
{
	shared_[0] = '\0';
	HMODULE module;
	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
	                        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                        reinterpret_cast<LPCSTR>(address), &module))
		return false;

	char file[PLATFORM_MAX_PATH];
	DWORD length = GetModuleFileNameA(module, file, sizeof(file));
	if (!length || length >= sizeof(file) || !Normalize(game, game_))
		return false;

	// Only opt into the split layout for Xenbase. Keep ordinary local
	// installs and custom sm_basepath deployments on the standard path.
	const char *leaf = strrchr(file, '\\');
	if (!leaf)
		return false;
	const char suffix[] = "\\xenbase\\addons\\sourcemod\\bin";
	size_t dirLength = leaf - file;
	if (dirLength < sizeof(suffix) - 1)
		return true;
	file[dirLength] = '\0';
	if (_stricmp(file + dirLength - sizeof(suffix) + 1, suffix))
		return true;
	file[dirLength - strlen("\\addons\\sourcemod\\bin")] = '\0';
	if (_stricmp(file, game_))
		strcpy(shared_, file);
	return true;
}
#endif

bool ContentPaths::SharedPath(const char *local, char *out) const
{
#if defined PLATFORM_WINDOWS
	char full[PLATFORM_MAX_PATH];
	if (!Enabled() || !Normalize(local, full) || !IsLocal(full))
		return false;

	int n = snprintf(out, PLATFORM_MAX_PATH, "%s%s", shared_, full + strlen(game_));
	return n > 0 && n < PLATFORM_MAX_PATH;
#else
	return false;
#endif
}

bool ContentPaths::ResolveRead(char *path, bool code) const
{
#if defined PLATFORM_WINDOWS
	char shared[PLATFORM_MAX_PATH];
	if (Enabled() && (code || Missing(path)) && SharedPath(path, shared) && !Missing(shared))
	{
		strcpy(path, shared);
		return true;
	}
#endif
	return false;
}

#if defined PLATFORM_WINDOWS
bool ContentPaths::PrepareDirectory(char *path) const
{
	if (!PrepareWrite(path))
		return false;
	if (CreateDirectoryA(path, nullptr))
		return true;
	if (GetLastError() != ERROR_ALREADY_EXISTS)
		return false;
	DWORD attributes = GetFileAttributesA(path);
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}
#endif

bool ContentPaths::PrepareWrite(char *local, bool preserve, bool createParents) const
{
#if defined PLATFORM_WINDOWS
	if (!Enabled())
		return true;

	char full[PLATFORM_MAX_PATH];
	if (!Normalize(local, full) || !IsLocal(full) || !full[strlen(game_)])
		return false;

	strcpy(local, full);
	if (!Missing(local))
		return true;
	if (createParents)
	{
		for (char *p = full + strlen(game_) + 1; *p; ++p)
		{
			if (*p != '\\')
				continue;
			*p = '\0';
			if (!CreateDirectoryA(full, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
				return false;
			*p = '\\';
		}
	}

	if (preserve && ResolveRead(full))
	{
		if (!CopyFileA(full, local, TRUE))
			return GetLastError() == ERROR_FILE_EXISTS;
		SetFileAttributesA(local, FILE_ATTRIBUTE_NORMAL);
	}
#endif
	return true;
}

#if defined PLATFORM_WINDOWS
bool ContentPaths::Normalize(const char *path, char *out)
{
	DWORD n = GetFullPathNameA(path, PLATFORM_MAX_PATH, out, nullptr);
	return n && n < PLATFORM_MAX_PATH;
}

bool ContentPaths::IsLocal(const char *path) const
{
	size_t n = strlen(game_);
	return !_strnicmp(path, game_, n) && (path[n] == '\\' || !path[n]);
}

bool ContentPaths::Missing(const char *path)
{
	if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
		return false;
	DWORD error = GetLastError();
	return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}
#endif

} // namespace SourceMod
