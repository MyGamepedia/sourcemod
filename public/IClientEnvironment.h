#ifndef _INCLUDE_SOURCEMOD_CLIENT_ENVIRONMENT_H_
#define _INCLUDE_SOURCEMOD_CLIENT_ENVIRONMENT_H_

#include <IShareSys.h>

#define SMINTERFACE_CLIENTENVIRONMENT_NAME    "IClientEnvironment"
#define SMINTERFACE_CLIENTENVIRONMENT_VERSION 1

namespace SourceMod
{
	// Optional for extensions. The core owns neither the client module nor its interfaces.
	class IClientEnvironment : public SMInterface
	{
	public:
		const char *GetInterfaceName() override { return SMINTERFACE_CLIENTENVIRONMENT_NAME; }
		unsigned int GetInterfaceVersion() override { return SMINTERFACE_CLIENTENVIRONMENT_VERSION; }

		// A null factory means the local client is unavailable. Never load client.dll on demand.
		using Factory = void *(*)(const char *name, int *returnCode);
		virtual Factory GetClientFactory() const = 0;
	};
}

#endif // _INCLUDE_SOURCEMOD_CLIENT_ENVIRONMENT_H_
