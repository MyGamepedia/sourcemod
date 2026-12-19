#pragma once

#include <IShareSys.h>
#include <sm_platform.h>

namespace SourceMod {

// Optional interface for physical paths produced by ISourceMod::BuildPath.
// All buffers must hold PLATFORM_MAX_PATH bytes. The caller owns the buffers.
class IContentPaths : public SMInterface
{
public:
	unsigned int GetInterfaceVersion() override { return 1; }
	const char *GetInterfaceName() override { return "IContentPaths"; }

	// Replace a missing local file with its shared path when available.
	virtual void ResolveRead(char *path) = 0;
	// Validate a local destination and create its parent directories.
	virtual bool PrepareWrite(char *path) = 0;
	// For directory scans: try the local directory before this fallback.
	virtual bool SharedPath(const char *local, char *shared) = 0;

	static IContentPaths *Request(IShareSys *sys, IExtension *owner)
	{
		SMInterface *iface = nullptr;
		if (!sys->RequestInterface("IContentPaths", 1, owner, &iface))
			return nullptr;
		return static_cast<IContentPaths *>(iface);
	}
};

} // namespace SourceMod
