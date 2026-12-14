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

#include "EventManager.h"
#if SOURCE_ENGINE == SE_BMS
#include "ClientPlayerManager.h"
#endif
#include "PlayerManager.h"
#include "logic_bridge.h"
#include <bridge/include/ILogger.h>
#include <bridge/include/IScriptManager.h>
#include <vector>

EventManager g_EventManager;

SH_DECL_HOOK2(IGameEventManager2, FireEvent, SH_NOATTRIB, 0, bool, IGameEvent *, bool);
#if SOURCE_ENGINE == SE_BMS
SH_DECL_HOOK1(IGameEventManager2, FireEventClientSide, SH_NOATTRIB, 0, bool, IGameEvent *);
SH_DECL_HOOK1(IGameEventManager2, LoadEventsFromFile, SH_NOATTRIB, 0, int, const char *);
#endif

static const ParamType GAMEEVENT_PARAMS[] = {Param_Cell, Param_String, Param_Cell};

class EventForwardFilter : public IForwardFilter
{
public:
	explicit EventForwardFilter(EventInfo &info) : info_(info) {}

	void Preprocess(IPluginFunction *fun, sp::CallArgs &args) override
	{
		args.argv[2].u.value = info_.bDontBroadcast;
	}

private:
	EventInfo &info_;
};

struct EventRegistration
{
	IPlugin *plugin;
	IPluginFunction *function;
	EventHookMode mode;
	bool pending;
};

// The engine keys listeners by pointer and remembers their side. One stable
// listener per (side, name) also lets RemoveListener drop just that subscription.
struct EventHook : public IGameEventListener2
{
	EventHook(const char *name, EventSide side) : name(name), side(side) {}

	~EventHook()
	{
		if (pre)
			forwardsys->ReleaseForward(pre);
		if (post)
			forwardsys->ReleaseForward(post);
	}

	void FireGameEvent(IGameEvent *) override
	{
		// SourceHook dispatches the forwards around the entire listener loop.
	}
#if SOURCE_ENGINE >= SE_LEFT4DEAD
	int GetEventDebugID() override { return EVENT_DEBUG_ID_INIT; }
#endif

	bool Listen()
	{
		return gameevents->FindListener(this, name.c_str())
		    || gameevents->AddListener(this, name.c_str(), side == EventSide::Server);
	}

	IChangeableForward *&Forward(EventHookMode mode)
	{
		return mode == EventHookMode_Pre ? pre : post;
	}

	bool Add(IPluginFunction *function, EventHookMode mode)
	{
		auto &forward = Forward(mode);
		if (!forward)
		{
			ExecType type = mode == EventHookMode_Pre ? ET_Hook : ET_Ignore;
			forward = forwardsys->CreateForwardEx(nullptr, type, 3, GAMEEVENT_PARAMS);
		}
		if (!forward || (!active && !forward->AddFunction(function)))
			return false;

		// Do not extend a running forward or deliver a late Post without its copy.
		IPlugin *plugin = scripts->FindPluginByContext(function->GetParentContext());
		registrations.push_back({plugin, function, mode, active != 0});
		if (active)
			hasPending = true;
		else if (mode == EventHookMode_Post)
			copies++;
		return true;
	}

	void ActivatePending()
	{
		if (!hasPending)
			return;
		for (auto &entry : registrations)
		{
			if (!entry.pending)
				continue;
			Forward(entry.mode)->AddFunction(entry.function);
			entry.pending = false;
			if (entry.mode == EventHookMode_Post)
				copies++;
		}
		hasPending = false;
	}

	// ForwardSys may already have removed a plugin's callbacks on unload.
	void Remove(size_t index)
	{
		const auto &entry = registrations[index];
		if (!entry.pending)
		{
			Forward(entry.mode)->RemoveFunction(entry.function);
			if (entry.mode == EventHookMode_Post)
				copies--;
		}
		registrations.erase(registrations.begin() + index);
	}

	static bool matches(const char *key, const EventHook *hook)
	{
		return strcmp(key, hook->name.c_str()) == 0;
	}
	static uint32_t hash(const detail::CharsAndLength &key) { return key.hash(); }

	std::string name;
	EventSide side;
	std::vector<EventRegistration> registrations;
	IChangeableForward *pre = nullptr;
	IChangeableForward *post = nullptr;
	unsigned int copies = 0;
	unsigned int active = 0;
	bool hasPending = false;
};

void EventManager::OnSourceModAllInitialized()
{
	SH_ADD_HOOK(IGameEventManager2, FireEvent, gameevents, SH_MEMBER(this, &EventManager::OnFireEvent), false);
	SH_ADD_HOOK(IGameEventManager2, FireEvent, gameevents, SH_MEMBER(this, &EventManager::OnFireEvent_Post), true);
#if SOURCE_ENGINE == SE_BMS
	SH_ADD_HOOK(IGameEventManager2, LoadEventsFromFile, gameevents, SH_MEMBER(this, &EventManager::OnLoadEventsFromFile_Post), true);
	if (g_bClientInEnvironment)
	{
		m_ClientPreId = SH_ADD_HOOK(IGameEventManager2, FireEventClientSide, gameevents,
		                            SH_MEMBER(this, &EventManager::OnFireEventClient), false);
		m_ClientPostId = SH_ADD_HOOK(IGameEventManager2, FireEventClientSide, gameevents,
		                             SH_MEMBER(this, &EventManager::OnFireEventClient_Post), true);
		if (!HasClientEvents())
		{
			if (m_ClientPreId)
				SH_REMOVE_HOOK_ID(m_ClientPreId);
			if (m_ClientPostId)
				SH_REMOVE_HOOK_ID(m_ClientPostId);
			m_ClientPreId = m_ClientPostId = 0;
			logger->LogError("[SM] Failed to hook IGameEventManager2::FireEventClientSide");
		}
	}
#endif
	scripts->AddPluginsListener(this);

	HandleAccess sec;
	sec.access[HandleAccess_Read] = 0;
	sec.access[HandleAccess_Delete] = HANDLE_RESTRICT_IDENTITY | HANDLE_RESTRICT_OWNER;
	sec.access[HandleAccess_Clone] = HANDLE_RESTRICT_IDENTITY | HANDLE_RESTRICT_OWNER;
	m_EventType = handlesys->CreateType("GameEvent", this, 0, nullptr, &sec, g_pCoreIdent, nullptr);
}

void EventManager::OnSourceModShutdown()
{
	scripts->RemovePluginsListener(this);
	SH_REMOVE_HOOK(IGameEventManager2, FireEvent, gameevents, SH_MEMBER(this, &EventManager::OnFireEvent), false);
	SH_REMOVE_HOOK(IGameEventManager2, FireEvent, gameevents, SH_MEMBER(this, &EventManager::OnFireEvent_Post), true);
#if SOURCE_ENGINE == SE_BMS
	SH_REMOVE_HOOK(IGameEventManager2, LoadEventsFromFile, gameevents, SH_MEMBER(this, &EventManager::OnLoadEventsFromFile_Post), true);
	if (HasClientEvents())
	{
		SH_REMOVE_HOOK_ID(m_ClientPreId);
		SH_REMOVE_HOOK_ID(m_ClientPostId);
		m_ClientPreId = m_ClientPostId = 0;
	}
#endif
	for (auto *map : {&m_ServerHooks, &m_ClientHooks})
	{
		for (auto it = map->iter(); !it.empty(); it.next())
		{
			gameevents->RemoveListener(*it);
			delete *it;
		}
		map->clear();
	}
	handlesys->RemoveType(m_EventType, g_pCoreIdent);
}

void EventManager::RestoreListeners()
{
	// Reset() discards registrations. Descriptors may return over multiple loads.
#if SOURCE_ENGINE == SE_BMS
	ClientPlayers::RestoreListeners();
#endif
	for (auto *map : {&m_ServerHooks, &m_ClientHooks})
	{
		for (auto it = map->iter(); !it.empty(); it.next())
			(*it)->Listen();
	}
}

void EventManager::OnSourceModLevelChange(const char *)
{
	RestoreListeners();
}

void EventManager::RemoveHook(EventHook *hook)
{
	Hooks(hook->side).remove(hook->name.c_str());
	gameevents->RemoveListener(hook);
	delete hook;
}

void EventManager::OnPluginUnloaded(IPlugin *plugin)
{
	std::vector<EventHook *> unused;
	for (auto *map : {&m_ServerHooks, &m_ClientHooks})
	{
		for (auto it = map->iter(); !it.empty(); it.next())
		{
			auto *hook = *it;
			for (size_t i = hook->registrations.size(); i > 0; --i)
			{
				if (hook->registrations[i - 1].plugin == plugin)
					hook->Remove(i - 1);
			}
			if (!hook->active && hook->registrations.empty())
				unused.push_back(hook);
		}
	}
	for (auto *hook : unused)
		RemoveHook(hook);
}

EventHookError EventManager::HookEvent(const char *name, IPluginFunction *function, EventHookMode mode, EventSide side)
{
	if (side == EventSide::Client && !HasClientEvents())
		return EventHookErr_InvalidEvent;

	auto &map = Hooks(side);
	EventHook *hook;
	if (!map.retrieve(name, &hook))
	{
		hook = new EventHook(name, side);
		if (!hook->Listen())
		{
			delete hook;
			return EventHookErr_InvalidEvent;
		}
		map.insert(name, hook);
	}
	else if (!hook->Listen())
	{
		return EventHookErr_InvalidEvent;
	}

	if (!hook->Add(function, mode))
	{
		if (!hook->active && hook->registrations.empty())
			RemoveHook(hook);
		return EventHookErr_InvalidCallback;
	}
	return EventHookErr_Okay;
}

EventHookError EventManager::UnhookEvent(const char *name, IPluginFunction *function, EventHookMode mode, EventSide side)
{
	EventHook *hook;
	if (!Hooks(side).retrieve(name, &hook))
		return EventHookErr_NotActive;

	for (size_t i = 0; i < hook->registrations.size(); ++i)
	{
		const auto &entry = hook->registrations[i];
		if (entry.function != function || entry.mode != mode)
			continue;

		hook->Remove(i);
		if (!hook->active && hook->registrations.empty())
			RemoveHook(hook);
		return EventHookErr_Okay;
	}
	return EventHookErr_InvalidCallback;
}

Handle_t EventManager::CreateEvent(IPluginContext *context, const char *name, bool force)
{
	IGameEvent *event = gameevents->CreateEvent(name, force);
	if (!event)
		return BAD_HANDLE;

	auto *info = new EventInfo(event, context->GetIdentity(), EventSide::Server, false);
	Handle_t handle = handlesys->CreateHandle(m_EventType, info, info->pOwner, g_pCoreIdent, nullptr);
	if (handle == BAD_HANDLE)
		OnHandleDestroy(m_EventType, info);
	return handle;
}

void EventManager::OnHandleDestroy(HandleType_t type, void *object)
{
	auto *info = static_cast<EventInfo *>(object);
	// Callback handles refer to stack data. Created handles own an event until
	// Fire transfers it to the engine, or Cancel/plugin unload destroys it.
	if (info->pOwner)
	{
		if (info->pEvent)
			gameevents->FreeEvent(info->pEvent);
		delete info;
	}
}

void EventManager::FireEvent(IGameEvent *event, EventSide side, bool dontBroadcast)
{
#if SOURCE_ENGINE == SE_BMS
	if (side == EventSide::Client)
	{
		gameevents->FireEventClientSide(event);
		return;
	}
#endif
	gameevents->FireEvent(event, dontBroadcast);
}

void EventManager::FireEventToClient(EventInfo *pInfo, IClient *pClient)
{
	// The IClient vtable is +sizeof(void *) from the IGameEventListener2 (CBaseClient) vtable due to multiple inheritance.
	IGameEventListener2 *pGameClient = (IGameEventListener2 *)((intptr_t)pClient - sizeof(void *));
	pGameClient->FireGameEvent(pInfo->pEvent);
}

bool EventManager::BeginEvent(IGameEvent *event, EventSide side, bool &dontBroadcast)
{
	EventHook *hook = nullptr;
	Hooks(side).retrieve(event->GetName(), &hook);
	m_EventStack.push({hook, nullptr});
	if (!hook)
		return true;

	hook->active++;
	cell_t result = Pl_Continue;
	if (hook->pre && hook->pre->GetFunctionCount())
	{
		EventInfo info(event, nullptr, side, dontBroadcast);
		Handle_t handle = handlesys->CreateHandle(m_EventType, &info, nullptr, g_pCoreIdent, nullptr);
		if (handle != BAD_HANDLE)
		{
			EventForwardFilter filter(info);
			hook->pre->PushCell(handle);
			hook->pre->PushString(hook->name.c_str());
			hook->pre->PushCell(dontBroadcast);
			hook->pre->Execute(&result, &filter);
			dontBroadcast = info.bDontBroadcast;

			HandleSecurity sec(nullptr, g_pCoreIdent);
			handlesys->FreeHandle(handle, &sec);
		}
	}

	// Both the engine and a blocked Pre consume the original. Only this frame
	// owns the Post snapshot, even if a listener unsubscribes during dispatch.
	if (hook->copies)
	{
		auto *copy = gameevents->DuplicateEvent(event);
		m_EventStack.front().copy = copy;
		if (!copy)
			logger->LogError("[SM] Could not duplicate event '%s' for Post", hook->name.c_str());
	}
	if (result >= Pl_Handled)
	{
		gameevents->FreeEvent(event);
		return false;
	}
	return true;
}

void EventManager::EndEvent(bool dontBroadcast)
{
	EventDispatch frame = m_EventStack.front();
	m_EventStack.pop();
	auto *hook = frame.hook;
	if (!hook)
		return;

	if (hook->post && hook->post->GetFunctionCount() && (frame.copy || !hook->copies))
	{
		EventInfo info(frame.copy, nullptr, hook->side, dontBroadcast);
		Handle_t handle = BAD_HANDLE;
		if (frame.copy)
			handle = handlesys->CreateHandle(m_EventType, &info, nullptr, g_pCoreIdent, nullptr);

		if (!frame.copy || handle != BAD_HANDLE)
		{
			hook->post->PushCell(handle);
			hook->post->PushString(hook->name.c_str());
			hook->post->PushCell(dontBroadcast);
			hook->post->Execute(nullptr);
		}
		if (handle != BAD_HANDLE)
		{
			HandleSecurity sec(nullptr, g_pCoreIdent);
			handlesys->FreeHandle(handle, &sec);
		}
	}
	if (frame.copy)
		gameevents->FreeEvent(frame.copy);

	if (--hook->active == 0)
	{
		if (hook->registrations.empty())
			RemoveHook(hook);
		else
			hook->ActivatePending();
	}
}

bool EventManager::OnFireEvent(IGameEvent *event, bool dontBroadcast)
{
	if (!event)
		RETURN_META_VALUE(MRES_IGNORED, false);

	bool broadcast = dontBroadcast;
	if (!BeginEvent(event, EventSide::Server, broadcast))
		RETURN_META_VALUE(MRES_SUPERCEDE, false);
	if (broadcast != dontBroadcast)
		RETURN_META_VALUE_NEWPARAMS(MRES_IGNORED, true, &IGameEventManager2::FireEvent, (event, broadcast));

	RETURN_META_VALUE(MRES_IGNORED, true);
}

bool EventManager::OnFireEvent_Post(IGameEvent *event, bool dontBroadcast)
{
	if (event)
		EndEvent(dontBroadcast);
	RETURN_META_VALUE(MRES_IGNORED, true);
}

#if SOURCE_ENGINE == SE_BMS
bool EventManager::OnFireEventClient(IGameEvent *event)
{
	if (!event)
		RETURN_META_VALUE(MRES_IGNORED, false);

	bool dontBroadcast = true;
	if (!BeginEvent(event, EventSide::Client, dontBroadcast))
		RETURN_META_VALUE(MRES_SUPERCEDE, false);
	RETURN_META_VALUE(MRES_IGNORED, true);
}

bool EventManager::OnFireEventClient_Post(IGameEvent *event)
{
	if (event)
		EndEvent(true);
	RETURN_META_VALUE(MRES_IGNORED, true);
}

int EventManager::OnLoadEventsFromFile_Post(const char *)
{
	RestoreListeners();
	RETURN_META_VALUE(MRES_IGNORED, 0);
}
#endif
