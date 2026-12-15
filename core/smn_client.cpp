/**
 * vim: set ts=4 sw=4 tw=99 noet :
 * =============================================================================
 * SourceMod
 * Copyright (C) 2004-2010 AlliedModders LLC.  All rights reserved.
 * =============================================================================
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License, version 3.0, as published by the
 * Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * As a special exception, AlliedModders LLC gives you permission to link the
 * code of this program (as well as its derivative works) to "Half-Life 2," the
 * "Source Engine," the "SourcePawn JIT," and any Game MODs that run on software
 * by the Valve Corporation.  You must obey the GNU General Public License in
 * all respects for all other code used.  Additionally, AlliedModders LLC grants
 * this exception to all derivative works.  AlliedModders LLC defines further
 * exceptions, found in LICENSE.txt (as of this writing, version JULY-31-2007),
 * or <http://www.sourcemod.net/license.php>.
 *
 * Version: $Id$
 */

#include "sm_globals.h"
#include "sourcemod.h"
#include "sourcemm_api.h"
#if SOURCE_ENGINE == SE_BMS
#include <ITranslator.h>
#include <amtl/am-raii.h>
#include <cdll_int.h>
#include <icliententitylist.h>
#include <icvar.h>
#include <string>

// Listen alongside the UI instead of replacing the process-wide spew callback.
class LocalConsoleOutput final : public IConsoleDisplayFunc
{
public:
	explicit LocalConsoleOutput(size_t limit) : limit_(limit) {}

	void ColorPrint(const Color &, const char *text) override { Print(text); }
	void DPrint(const char *text) override { Print(text); }
	void Print(const char *text) override
	{
		size_t remaining = limit_ - output_.size();
		if (remaining && text)
			output_.append(text, strnlen(text, remaining));
	}

	void Clear() { output_.clear(); }
	const char *Text() const { return output_.c_str(); }

private:
	size_t limit_;
	std::string output_;
};

#endif

enum class LocalCommandMode
{
	Server,
	Client,
	Unrestricted,
	Capture
};

static cell_t RunLocalClientCommand(IPluginContext *context, const cell_t *params, LocalCommandMode mode)
{
#if SOURCE_ENGINE == SE_BMS
	if (!g_bClientInEnvironment || !g_pEngineClient)
		return context->ThrowNativeError("No local Black Mesa engine client available");

	const bool capture = mode == LocalCommandMode::Capture;
	static bool capturing = false;
	if (capture)
	{
		if (!icvar || capturing)
			return context->ThrowNativeError("Local console capture is unavailable or already active");
		char *dest;
		if (params[2] <= 0 || context->LocalToString(params[1], &dest) != SP_ERROR_NONE)
			return context->ThrowNativeError("Invalid output buffer or length");
	}

	char command[512];
	size_t length;
	{
		DetectExceptions eh(context);
		auto previous = g_SourceMod.SetGlobalTarget(SOURCEMOD_SERVER_LANGUAGE);
		length = g_SourceMod.FormatString(command, sizeof(command), context, params, capture ? 3 : 1);
		g_SourceMod.SetGlobalTarget(previous);
		if (eh.HasException())
			return 0;
	}
	// ServerCmd formats "cmd %s" into a 255-byte buffer in Black Mesa.
	if (mode == LocalCommandMode::Server && length > 250)
		return context->ThrowNativeError("Server command exceeds 250 bytes");
	if (length >= sizeof(command) - 1)
		return context->ThrowNativeError("Local client command exceeds 510 bytes");

	switch (mode)
	{
		case LocalCommandMode::Server:
			g_pEngineClient->ServerCmd(command, true);
			return 0;
		case LocalCommandMode::Client:
			g_pEngineClient->ClientCmd(command);
			return 0;
		case LocalCommandMode::Unrestricted:
			g_pEngineClient->ClientCmd_Unrestricted(command);
			return 0;
		case LocalCommandMode::Capture:
			break;
	}

	// Keep one extra byte so StringToLocalUTF8 can detect truncation.
	LocalConsoleOutput output(params[2]);
	{
		capturing = true;
		icvar->InstallConsoleDisplayFunc(&output);
		auto cleanup = ke::MakeScopeGuard([&output]() {
			icvar->RemoveConsoleDisplayFunc(&output);
			capturing = false;
		});
		output.Clear(); // Installing a listener may flush older messages.
		g_pEngineClient->ExecuteClientCmd(command);
	}
	const char *text = output.Text();
	if (params[2] == 1 || !*text)
		context->StringToLocal(params[1], params[2], "");
	else
		context->StringToLocalUTF8(params[1], params[2], text, nullptr);
	return 0;
#else
	return context->ThrowNativeError("Local client commands require Black Mesa");
#endif
}

template <LocalCommandMode mode>
static cell_t LocalCommandNative(IPluginContext *context, const cell_t *params)
{
	return RunLocalClientCommand(context, params, mode);
}

static cell_t GetRealTimeClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->realtime);
#endif
	return 0;
}

static cell_t GetFrameCountClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return g_pClientGlobals->framecount;
#endif
	return 0;
}

static cell_t GetAbsoluteFrameTimeClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->absoluteframetime);
#endif
	return 0;
}

static cell_t GetGameTimeClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->curtime);
#endif
	return 0;
}

static cell_t GetGameFrameTimeClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->frametime);
#endif
	return 0;
}

static cell_t GetGameTickCountClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return g_pClientGlobals->tickcount;
#endif
	return 0;
}

static cell_t GetTickIntervalClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->interval_per_tick);
#endif
	return 0;
}

static cell_t GetInterpolationAmountClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return sp_ftoc(g_pClientGlobals->interpolation_amount);
#endif
	return 0;
}

static cell_t GetSimTicksThisFrameClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return g_pClientGlobals->simTicksThisFrame;
#endif
	return 0;
}

static cell_t GetNetworkProtocolClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
		return g_pClientGlobals->network_protocol;
#endif
	return 0;
}

static cell_t GetNetworkBaseClient(IPluginContext *context, const cell_t *params)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientGlobals)
	{
		if (params[1] < 0 || params[2] < 0)
			return context->ThrowNativeError("Tick and entity index must be non-negative");
		return g_pClientGlobals->GetNetworkBase(params[1], params[2]);
	}
#endif
	return 0;
}

static cell_t GetTickedTimeClient(IPluginContext *, const cell_t *)
{
	return sp_ftoc(g_SourceMod.TickedTimeClient());
}

static cell_t GetMaxClientsClient(IPluginContext *, const cell_t *)
{
	return g_SourceMod.MaxClientsClient();
}

static cell_t GetMaxEntitiesClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientEntityList)
		return g_pClientEntityList->GetMaxEntities();
#endif
	return 0;
}

static cell_t GetEntityCountClient(IPluginContext *, const cell_t *params)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientEntityList)
		return g_pClientEntityList->NumberOfEntities(params[0] > 0 && params[1] != 0);
#endif
	return 0;
}

static cell_t GetHighestEntityIndexClient(IPluginContext *, const cell_t *)
{
#if SOURCE_ENGINE == SE_BMS
	if (g_pClientEntityList)
		return g_pClientEntityList->GetHighestEntityIndex();
#endif
	return -1;
}

static cell_t RequestFrameClient(IPluginContext *context, const cell_t *params)
{
	if (!context->GetFunctionById(params[1]))
		return context->ThrowNativeError("Invalid function id (%X)", params[1]);

#if SOURCE_ENGINE == SE_BMS
	g_SourceMod.RequestFrameClient(context, params[1], params[2]);
#endif
	return 0;
}

REGISTER_NATIVES(clientGlobalsNatives)
{
	{"ExecuteLocalClientCommand",             LocalCommandNative<LocalCommandMode::Client>},
	{"ExecuteLocalClientCommandEx",           LocalCommandNative<LocalCommandMode::Capture>},
	{"ExecuteLocalClientCommandUnrestricted", LocalCommandNative<LocalCommandMode::Unrestricted>},
	{"ExecuteLocalServerCommand",             LocalCommandNative<LocalCommandMode::Server>},
	{"GetAbsoluteFrameTimeClient",   GetAbsoluteFrameTimeClient},
	{"GetEntityCountClient",         GetEntityCountClient},
	{"GetFrameCountClient",          GetFrameCountClient},
	{"GetGameFrameTimeClient",       GetGameFrameTimeClient},
	{"GetGameTickCountClient",       GetGameTickCountClient},
	{"GetGameTimeClient",            GetGameTimeClient},
	{"GetHighestEntityIndexClient",  GetHighestEntityIndexClient},
	{"GetInterpolationAmountClient", GetInterpolationAmountClient},
	{"GetMaxClientsClient",          GetMaxClientsClient},
	{"GetMaxEntitiesClient",         GetMaxEntitiesClient},
	{"GetNetworkBaseClient",         GetNetworkBaseClient},
	{"GetNetworkProtocolClient",     GetNetworkProtocolClient},
	{"GetRealTimeClient",            GetRealTimeClient},
	{"GetSimTicksThisFrameClient",   GetSimTicksThisFrameClient},
	{"GetTickIntervalClient",        GetTickIntervalClient},
	{"GetTickedTimeClient",          GetTickedTimeClient},
	{"RequestFrameClient",           RequestFrameClient},
	{nullptr,                        nullptr},
};
