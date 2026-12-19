#include "BinaryChecks.h"
#include "logic_bridge.h"
#include <tier0/dbg.h>
#include <process.h>
#include <algorithm>

void BinaryChecks::BeforeLoad()
{
	if (phase_ != Phase::Idle)
		return;
	phase_ = Phase::Discovering;
	logicore.DiscoverBinaries();
	phase_ = Phase::Loading;
	Msg("[SM] Xenbase discovered %u plugins and %u extension candidates before loading.\n",
	    static_cast<unsigned>(plugins_), static_cast<unsigned>(files_.size() - plugins_));
}

void BinaryChecks::Add(const char *name, const char *path, bool plugin)
{
	if (phase_ != Phase::Discovering || Find(name))
		return;
	files_.emplace_back(name, path, plugin);
	if (plugin)
		++plugins_;
}

const char *BinaryChecks::PluginAt(size_t index) const
{
	return phase_ == Phase::Loading && index < plugins_ ? files_[index].name.c_str() : nullptr;
}

const char *BinaryChecks::Find(const char *name) const
{
	if (phase_ == Phase::Discovering || phase_ == Phase::Loading)
	{
		for (const auto &file : files_)
		{
			if (!_stricmp(name, file.name.c_str()))
				return file.path.c_str();
		}
	}
	return nullptr;
}

void BinaryChecks::SetActive(const char *path, bool active)
{
	for (auto &file : files_)
	{
		if (!_stricmp(path, file.path.c_str()))
		{
			file.active = active;
			return;
		}
	}
}

void BinaryChecks::AfterLoad()
{
	if (phase_ != Phase::Loading)
		return;

	// Keep every planned SMX, including failed opens. Only keep DLLs
	// requested by the loader, never arbitrary files in extensions/.
	files_.erase(std::remove_if(files_.begin(), files_.end(),
	                            [](const File &file) { return !file.active; }), files_.end());
	Check();
	Report("initial load");
	phase_ = Phase::WaitingForMap;
}

void BinaryChecks::OnFirstMap()
{
	if (phase_ != Phase::WaitingForMap)
		return;
	phase_ = Phase::Checking;
	for (auto &file : files_)
		file.check = file.active;
	worker_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Worker, this, 0, nullptr));
	if (!worker_)
	{
		// Fall back to at most one path per frame on resource exhaustion.
		Warning("SourceMod: Cannot start the Xenbase file check (errno %d), using frames.\n", errno);
		phase_ = Phase::FrameFallback;
	}
}

void BinaryChecks::Poll()
{
	if (phase_ == Phase::FrameFallback)
	{
		if (next_ < files_.size())
			CheckFile(files_[next_++]);
		if (next_ < files_.size())
			return;
	}
	else if (phase_ == Phase::Checking && WaitForSingleObject(worker_, 0) == WAIT_OBJECT_0)
	{
		CloseHandle(worker_);
		worker_ = nullptr;
	}
	else
	{
		return;
	}
	Report("first map");
	Release();
}

void BinaryChecks::Shutdown()
{
	if (worker_)
	{
		WaitForSingleObject(worker_, INFINITE);
		CloseHandle(worker_);
		worker_ = nullptr;
	}
	Release();
}

void BinaryChecks::Release()
{
	std::vector<File>().swap(files_);
	plugins_ = 0;
	next_ = 0;
	phase_ = Phase::Done;
}

unsigned __stdcall BinaryChecks::Worker(void *context)
{
	static_cast<BinaryChecks *>(context)->Check();
	return 0;
}

void BinaryChecks::CheckFile(File &file)
{
	file.error = ERROR_SUCCESS;
	if (!file.check)
		return;
	DWORD attributes = GetFileAttributesA(file.path.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES)
		file.error = GetLastError();
	else if (attributes & FILE_ATTRIBUTE_DIRECTORY)
		file.error = ERROR_FILE_NOT_FOUND;
}

void BinaryChecks::Check()
{
	for (auto &file : files_)
		CheckFile(file);
}

void BinaryChecks::Report(const char *stage)
{
	unsigned checked = 0;
	for (const auto &file : files_)
	{
		// An explicit unload may also occur while the worker is running.
		if (!file.active || !file.check)
			continue;
		++checked;
		if (!file.error)
			continue;

		char description[512] = {};
		FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
		               nullptr, file.error, 0, description, sizeof(description), nullptr);
		const char *path = file.path.c_str();
		const char *relative = strstr(path, "addons\\");
		if (file.error == ERROR_FILE_NOT_FOUND || file.error == ERROR_PATH_NOT_FOUND)
		{
			::Error("SourceMod: File %s is missing now. Let us know if it was anti malware false positive!"
			        "\n%s\nWindows Error %lu: %s", relative ? relative : path, path, file.error, description);
		}
		else
		{
			Warning("SourceMod: Cannot check %s. Windows Error %lu: %s\n", path, file.error, description);
		}
	}
	Msg("[SM] Xenbase checked %u startup files (%s).\n", checked, stage);
}
