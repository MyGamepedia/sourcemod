/**
 * vim: set ts=4 :
 * =============================================================================
 * SourceMod
 * Copyright (C) 2004-2008 AlliedModders LLC.  All rights reserved.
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
#include "sourcemm_api.h"
#include "EventManager.h"
#include "PlayerManager.h"
#include "logic_bridge.h"

static cell_t ChangeEventHook(IPluginContext *context, const cell_t *params, EventSide side,
                              bool remove, bool optional)
{
	char *name;
	context->LocalToString(params[1], &name);
	IPluginFunction *function = context->GetFunctionById(params[2]);
	if (!function)
		return context->ThrowNativeError("Invalid function id (%X)", params[2]);
	if (params[3] < EventHookMode_Pre || params[3] > EventHookMode_PostNoCopy)
		return context->ThrowNativeError("Invalid event hook mode (%d)", params[3]);

	auto mode = static_cast<EventHookMode>(params[3]);
	EventHookError err = remove ? g_EventManager.UnhookEvent(name, function, mode, side)
	                            : g_EventManager.HookEvent(name, function, mode, side);
	switch (err)
	{
		case EventHookErr_Okay:
			return 1;
		case EventHookErr_InvalidEvent:
			if (optional)
				return 0;
			return context->ThrowNativeError("Game event \"%s\" does not exist", name);
		case EventHookErr_NotActive:
			return context->ThrowNativeError("Game event \"%s\" has no active hook", name);
		default:
			return context->ThrowNativeError("Invalid hook callback specified for game event \"%s\"", name);
	}
}

static cell_t sm_HookEvent(IPluginContext *context, const cell_t *params)
{
	return ChangeEventHook(context, params, EventSide::Server, false, false);
}

static cell_t sm_HookEventEx(IPluginContext *context, const cell_t *params)
{
	return ChangeEventHook(context, params, EventSide::Server, false, true);
}

static cell_t sm_HookEventExClient(IPluginContext *context, const cell_t *params)
{
	return ChangeEventHook(context, params, EventSide::Client, false, true);
}

static cell_t sm_UnhookEvent(IPluginContext *context, const cell_t *params)
{
	return ChangeEventHook(context, params, EventSide::Server, true, false);
}

static cell_t sm_UnhookEventClient(IPluginContext *context, const cell_t *params)
{
	return ChangeEventHook(context, params, EventSide::Client, true, false);
}

static cell_t sm_CreateEvent(IPluginContext *context, const cell_t *params)
{
	char *name;
	context->LocalToString(params[1], &name);
	return g_EventManager.CreateEvent(context, name, params[2] != 0);
}

static cell_t FireCreatedEvent(IPluginContext *context, Handle_t handle, EventSide side, bool dontBroadcast)
{
	EventInfo *info;
	HandleSecurity sec(context->GetIdentity(), g_pCoreIdent);
	HandleError err = handlesys->ReadHandle(handle, g_EventManager.GetHandleType(), &sec, (void **)&info);
	if (err != HandleError_None)
		return context->ThrowNativeError("Invalid game event handle %x (error %d)", handle, err);
	if (context->GetIdentity() != info->pOwner)
		return context->ThrowNativeError("Game event \"%s\" could not be fired because it was not created by this plugin", info->pEvent->GetName());
	if (side == EventSide::Client && !g_EventManager.HasClientEvents())
		return context->ThrowNativeError("Local client events are unavailable");

	// Transfer ownership before entering any Pre/Post callbacks. A nested
	// Fire or Cancel cannot reuse the created handle after the engine frees it.
	IGameEvent *event = info->pEvent;
	info->pEvent = nullptr;
	handlesys->FreeHandle(handle, &sec);
	g_EventManager.FireEvent(event, side, dontBroadcast);
	return 1;
}

static cell_t sm_FireEvent(IPluginContext *context, const cell_t *params)
{
	return FireCreatedEvent(context, static_cast<Handle_t>(params[1]), EventSide::Server, params[2] != 0);
}

static cell_t sm_FireEventClient(IPluginContext *context, const cell_t *params)
{
	return FireCreatedEvent(context, static_cast<Handle_t>(params[1]), EventSide::Client, true);
}

static cell_t sm_FireEventToClient(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err = handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	if (pInfo->side == EventSide::Client)
		return pContext->ThrowNativeError("Cannot send a client event through the server");

	int client = params[2];
	CPlayer *pPlayer = g_Players.GetPlayerByIndex(client);

	if (!pPlayer)
	{
		return pContext->ThrowNativeError("Client index %d is invalid", client);
	}

	if (!pPlayer->IsConnected())
	{
		return pContext->ThrowNativeError("Client %d is not connected", client);
	}

	IClient *pClient = pPlayer->GetIClient();
	if (!pClient)
	{
		return pContext->ThrowNativeError("Sending events to fakeclients is not supported on this game (client %d)", client);
	}

	g_EventManager.FireEventToClient(pInfo, pClient);

	return 1;
}

static cell_t sm_CancelCreatedEvent(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	/* If identities do not match, don't cancel event */
	if (pContext->GetIdentity() != pInfo->pOwner)
	{
		return pContext->ThrowNativeError("Game event \"%s\" could not be canceled because it was not created by this plugin", pInfo->pEvent->GetName());
	}

	/* The handle still owns the event, so OnHandleDestroy will free it. */
	handlesys->FreeHandle(hndl, &sec);

	return 1;
}

static cell_t sm_GetEventName(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	pContext->StringToLocalUTF8(params[2], params[3], pInfo->pEvent->GetName(), NULL);

	return 1;
}

static cell_t sm_GetEventBool(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	bool defValue = false;
	if (params[0] > 2)
	{
		defValue = !!params[3];
	}

	return pInfo->pEvent->GetBool(key, defValue);
}

static cell_t sm_GetEventInt(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	int defValue = 0;
	if (params[0] > 2)
	{
		defValue = params[3];
	}

	return pInfo->pEvent->GetInt(key, defValue);
}

static cell_t sm_GetEventFloat(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	float defValue = 0.0f;
	if (params[0] > 2)
	{
		defValue = sp_ctof(params[3]);
	}

	float value = pInfo->pEvent->GetFloat(key, defValue);

	return sp_ftoc(value);
}

static cell_t sm_GetEventString(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	char *defValue = NULL;
	if (params[0] > 4)
	{
		pContext->LocalToString(params[5], &defValue);
	}

	const char *value = pInfo->pEvent->GetString(key, defValue ? defValue : "");
	pContext->StringToLocalUTF8(params[3], params[4], value, NULL);

	return 1;
}

static cell_t sm_SetEventBool(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	pInfo->pEvent->SetBool(key, params[3] ? true : false);

	return 1;
}

static cell_t sm_SetEventInt(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	pInfo->pEvent->SetInt(key, params[3]);

	return 1;
}

static cell_t sm_SetEventFloat(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key;
	pContext->LocalToString(params[2], &key);

	float value = sp_ctof(params[3]);
	pInfo->pEvent->SetFloat(key, value);

	return 1;
}

static cell_t sm_SetEventString(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	char *key, *value;
	pContext->LocalToString(params[2], &key);
	pContext->LocalToString(params[3], &value);

	pInfo->pEvent->SetString(key, value);

	return 1;
}

static cell_t sm_SetEventBroadcast(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	if (pInfo->side != EventSide::Client)
		pInfo->bDontBroadcast = params[2] != 0;

	return 1;
}

static cell_t sm_GetEventBroadcast(IPluginContext *pContext, const cell_t *params)
{
	Handle_t hndl = static_cast<Handle_t>(params[1]);
	HandleError err;
	EventInfo *pInfo;
	HandleSecurity sec(pContext->GetIdentity(), g_pCoreIdent);

	if ((err=handlesys->ReadHandle(hndl, g_EventManager.GetHandleType(), &sec, (void **)&pInfo))
		!= HandleError_None)
	{
		return pContext->ThrowNativeError("Invalid game event handle %x (error %d)", hndl, err);
	}

	return pInfo->bDontBroadcast;
}

REGISTER_NATIVES(gameEventNatives)
{
	{"HookEvent",			sm_HookEvent},
	{"HookEventEx",			sm_HookEventEx},
	{"UnhookEvent",			sm_UnhookEvent},
	{"HookEventExClient",	sm_HookEventExClient},
	{"UnhookEventClient",	sm_UnhookEventClient},
	{"FireEventClient",		sm_FireEventClient},
	{"CreateEvent",			sm_CreateEvent},
	{"FireEvent",			sm_FireEvent},
	{"CancelCreatedEvent",	sm_CancelCreatedEvent},
	{"GetEventName",		sm_GetEventName},
	{"GetEventBool",		sm_GetEventBool},
	{"GetEventInt",			sm_GetEventInt},
	{"GetEventFloat",		sm_GetEventFloat},
	{"GetEventString",		sm_GetEventString},
	{"SetEventBool",		sm_SetEventBool},
	{"SetEventInt",			sm_SetEventInt},
	{"SetEventFloat",		sm_SetEventFloat},
	{"SetEventString",		sm_SetEventString},
	{"SetEventBroadcast",   sm_SetEventBroadcast},

	// Transitional syntax support.
	{"Event.Fire",			sm_FireEvent},
	{"Event.FireClient",	sm_FireEventClient},
	{"Event.FireToClient",	sm_FireEventToClient},
	{"Event.Cancel",		sm_CancelCreatedEvent},
	{"Event.GetName",		sm_GetEventName},
	{"Event.GetBool",		sm_GetEventBool},
	{"Event.GetInt",		sm_GetEventInt},
	{"Event.GetFloat",		sm_GetEventFloat},
	{"Event.GetString",		sm_GetEventString},
	{"Event.SetBool",		sm_SetEventBool},
	{"Event.SetInt",		sm_SetEventInt},
	{"Event.SetFloat",		sm_SetEventFloat},
	{"Event.SetString",		sm_SetEventString},
	{"Event.BroadcastDisabled.set", sm_SetEventBroadcast},
	{"Event.BroadcastDisabled.get", sm_GetEventBroadcast},

	{NULL,					NULL}
};

