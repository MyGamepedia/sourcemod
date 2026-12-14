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

#ifndef _INCLUDE_SOURCEMOD_EVENTMANAGER_H_
#define _INCLUDE_SOURCEMOD_EVENTMANAGER_H_

#include "sm_globals.h"
#include "sourcemm_api.h"
#include <sm_namehashset.h>
#include <sh_stack.h>
#include <IHandleSys.h>
#include <IForwardSys.h>
#include <IPluginSys.h>

class IClient;

using namespace SourceHook;

enum class EventSide { Server, Client };

struct EventInfo
{
	EventInfo(IGameEvent *event, IdentityToken_t *owner, EventSide side, bool dontBroadcast)
	  : pEvent(event), pOwner(owner), side(side), bDontBroadcast(dontBroadcast)
	{
	}

	IGameEvent *pEvent;
	IdentityToken_t *pOwner;
	EventSide side;
	bool bDontBroadcast;
};

struct EventHook;

struct EventDispatch
{
	EventHook *hook;
	IGameEvent *copy;
};

enum EventHookMode
{
	EventHookMode_Pre,
	EventHookMode_Post,
	EventHookMode_PostNoCopy
};

enum EventHookError
{
	EventHookErr_Okay = 0,			/**< No error */
	EventHookErr_InvalidEvent,		/**< Specified event does not exist */
	EventHookErr_NotActive,			/**< Specified event has no active hook */
	EventHookErr_InvalidCallback,	/**< Specified event does not fire specified callback */ 
};

class EventManager :
	public SMGlobalClass,
	public IHandleTypeDispatch,
	public IPluginsListener
{
public:
	void OnSourceModAllInitialized() override;
	void OnSourceModLevelChange(const char *mapName) override;
	void OnSourceModShutdown() override;
	void OnHandleDestroy(HandleType_t type, void *object) override;
	void OnPluginUnloaded(IPlugin *plugin) override;

	HandleType_t GetHandleType() const { return m_EventType; }
	bool HasClientEvents() const { return m_ClientPreId && m_ClientPostId; }

	EventHookError HookEvent(const char *name, IPluginFunction *function, EventHookMode mode, EventSide side);
	EventHookError UnhookEvent(const char *name, IPluginFunction *function, EventHookMode mode, EventSide side);
	Handle_t CreateEvent(IPluginContext *context, const char *name, bool force);
	void FireEvent(IGameEvent *event, EventSide side, bool dontBroadcast);
	void FireEventToClient(EventInfo *pInfo, IClient *pClient);

private:
	using HookMap = NameHashSet<EventHook *>;
	HookMap &Hooks(EventSide side) { return side == EventSide::Client ? m_ClientHooks : m_ServerHooks; }
	void RestoreListeners();
	void RemoveHook(EventHook *hook);

	bool BeginEvent(IGameEvent *event, EventSide side, bool &dontBroadcast);
	void EndEvent(bool dontBroadcast);

	bool OnFireEvent(IGameEvent *event, bool dontBroadcast);
	bool OnFireEvent_Post(IGameEvent *event, bool dontBroadcast);
#if SOURCE_ENGINE == SE_BMS
	bool OnFireEventClient(IGameEvent *event);
	bool OnFireEventClient_Post(IGameEvent *event);
	int OnLoadEventsFromFile_Post(const char *filename);
#endif

	HandleType_t m_EventType = 0;
	int m_ClientPreId = 0;
	int m_ClientPostId = 0;
	HookMap m_ServerHooks;
	HookMap m_ClientHooks;
	CStack<EventDispatch> m_EventStack;
};

extern EventManager g_EventManager;

#endif // _INCLUDE_SOURCEMOD_EVENTMANAGER_H_
