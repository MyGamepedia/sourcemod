#pragma once

#include "sm_globals.h"
#include <windows.h>
#include <string>
#include <vector>
#include <bridge/include/CoreProvider.h>

// The main thread owns the plan and activation flags. The worker only
// reads stable paths and the check flags captured before it starts.
class BinaryChecks final : public SourceMod::IStartupBinaries
{
public:
	void BeforeLoad();

	// Discovery visits plugins first, shared root before mod. The first
	// physical variant wins even if it vanishes before the loader runs.
	void Add(const char *name, const char *path, bool plugin) override;
	const char *PluginAt(size_t index) const override;
	const char *Find(const char *name) const override;
	void SetActive(const char *path, bool active) override;
	void AfterLoad();
	void OnFirstMap();
	void Poll();
	void Shutdown();

private:
	enum class Phase { Idle, Discovering, Loading, WaitingForMap, Checking, FrameFallback, Done };

	struct File
	{
		File(const char *name, const char *path, bool plugin)
		  : name(name), path(path), active(plugin) {}
		std::string name;
		std::string path;
		bool active;
		bool check = true;
		DWORD error = ERROR_SUCCESS;
	};
	void Release();
	static unsigned __stdcall Worker(void *context);
	static void CheckFile(File &file);
	void Check();
	void Report(const char *stage);

	std::vector<File> files_;
	size_t plugins_ = 0;
	size_t next_ = 0;
	HANDLE worker_ = nullptr;
	Phase phase_ = Phase::Idle;
};
