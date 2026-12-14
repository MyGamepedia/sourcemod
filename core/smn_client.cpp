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
#include <icliententitylist.h>
#endif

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
