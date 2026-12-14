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
#include "sourcemm_api.h"
#include "logic_bridge.h"
#include "ClientPlayerManager.h"
#include <IForwardSys.h>
#include <icliententitylist.h>
#include <vector>

namespace ClientPlayers
{
using Event = ClientPlayerManager::Event;

static const char *const forwardNames[] = {
	"OnClientConnectClient",
	"OnClientConnectedClient",
	"OnClientPutInServerClient",
	"OnClientInfoChangedClient",
	"OnClientDisconnectClient",
	"OnClientDisconnectClient_Post",
};
static_assert(sizeof(forwardNames) / sizeof(*forwardNames) == static_cast<size_t>(Event::Count),
              "Each transition needs a forward");
static IForward *forwards[static_cast<size_t>(Event::Count)];

static void Notify(Event event, int client)
{
	auto forward = forwards[static_cast<size_t>(event)];
	forward->PushCell(client);
	forward->Execute();
}

static ClientPlayerManager players(Notify);
static bool initialized;
static bool mapActive;
static bool dirty;

// FireGameEvent runs inside the engine's listener loop. Copy only what is
// needed and run plugin code later, outside that loop and the table callbacks.
struct PendingEvent
{
	Event type;
	int client;
	player_info_t info;
};
static std::vector<PendingEvent> pending;

class ClientEventListener final : public IGameEventListener2
{
public:
	void FireGameEvent(IGameEvent *event) override
	{
		if (!mapActive)
			return;

		dirty = true;
		const char *name = event->GetName();
		if (strcmp(name, "player_info") == 0)
			return; // Read the complete record from userinfo at the next update.

		PendingEvent item{};
		item.info.userID = event->GetInt("userid", -1);
		if (strcmp(name, "player_connect_client") == 0)
		{
			int slot = event->GetInt("index", -1);
			if (slot < 0 || slot >= ABSOLUTE_PLAYER_LIMIT)
				return;
			item.type = Event::Connect;
			item.client = slot + 1;
			item.info.fakeplayer = event->GetInt("bot") != 0;
			strncpy(item.info.name, event->GetString("name"), sizeof(item.info.name) - 1);
		}
		else if (strcmp(name, "player_activate") == 0)
			item.type = Event::PutInServer;
		else if (strcmp(name, "player_disconnect") == 0)
			item.type = Event::Disconnect;
		else
			return;
		pending.push_back(item);
	}
};
static ClientEventListener listener;

void RestoreListeners()
{
	if (!initialized)
		return;
	for (const char *name : {"player_connect_client", "player_info", "player_activate", "player_disconnect"})
	{
		if (!gameevents->FindListener(&listener, name))
			gameevents->AddListener(&listener, name, false);
	}
}

void Initialize()
{
	if (!g_pEngineClient || !g_pClientGlobals || !gameevents)
		return;
	for (size_t i = 0; i < static_cast<size_t>(Event::Count); ++i)
		forwards[i] = forwardsys->CreateForward(forwardNames[i], ET_Ignore, 1, nullptr, Param_Cell);
	initialized = true;
	// Subscribe before signon. LevelInitPreEntity may already be too late
	// for the local player's activation on a listen server.
	RestoreListeners();
}

void Shutdown()
{
	if (!initialized)
		return;
	EndMap();
	initialized = false;
	gameevents->RemoveListener(&listener);
	for (auto &forward : forwards)
	{
		forwardsys->ReleaseForward(forward);
		forward = nullptr;
	}
}

void SetLimit(int limit)
{
	players.SetLimit(limit);
	dirty = true;
}

void BeginMap()
{
	if (!initialized)
		return;
	EndMap();
	RestoreListeners();
	mapActive = true;
	dirty = true;
}

void EndMap()
{
	mapActive = false;
	pending.clear();
	players.Reset();
}

void Synchronize(bool snapshot)
{
	if (!mapActive || !players.Limit())
		return;
	if (!g_pEngineClient->IsConnected())
	{
		pending.clear();
		players.Reset();
		return;
	}
	if (!snapshot && !dirty)
		return;

	dirty = false;
	std::vector<PendingEvent> batch;
	batch.swap(pending);
	for (const auto &item : batch)
	{
		if (item.type == Event::Connect)
			players.Connect(item.client, item.info);
		else if (item.type == Event::PutInServer)
			players.Activate(item.info.userID);
		else
			players.Leave(item.info.userID);
	}

	// Also covers players already present before we subscribed. Entity
	// presence can establish activation but loss of PVS never removes it.
	int local = g_pEngineClient->GetLocalPlayer();
	for (int i = 1; i <= players.Limit(); ++i)
	{
		player_info_t info{};
		if (!g_pEngineClient->GetPlayerInfo(i, &info))
		{
			players.Update(i, nullptr, false);
			continue;
		}
		const auto *current = players.Get(i);
		bool needsActivation = !current->IsInGame() || current->info.userID != info.userID;
		// A render-only pass can see the old entity before a slot replacement
		// is applied. Only use entity evidence after processing a snapshot.
		bool fallback = snapshot && needsActivation &&
		                (i == local || (g_pClientEntityList && g_pClientEntityList->GetClientEntity(i)));
		players.Update(i, &info, fallback);
	}
}

static const CClientPlayer *GetPlayer(IPluginContext *ctx, int client, bool requireConnected)
{
	auto player = players.Get(client);
	if (!player)
	{
		ctx->ThrowNativeError("Client index %d is invalid", client);
		return nullptr;
	}
	if (requireConnected && !player->IsConnected())
	{
		ctx->ThrowNativeError("Client %d is not connected", client);
		return nullptr;
	}
	return player;
}

static cell_t IsLocalClientConnected(IPluginContext *, const cell_t *)
{
	return g_pEngineClient && g_pEngineClient->IsConnected();
}

static cell_t IsLocalClientInGame(IPluginContext *, const cell_t *)
{
	return g_pEngineClient && g_pEngineClient->IsInGame();
}

static cell_t IsClientConnectedClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], false);
	return player && player->IsConnected();
}

static cell_t IsClientInGameClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], false);
	return player && player->IsInGame();
}

static cell_t IsFakeClientClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], true);
	return player && player->info.fakeplayer;
}

static cell_t GetClientCountClient(IPluginContext *, const cell_t *params)
{
	return players.Count(params[1] != 0);
}

static cell_t GetClientUserIdClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], true);
	return player ? player->info.userID : 0;
}

static cell_t GetClientOfUserIdClient(IPluginContext *, const cell_t *params)
{
	return players.FromUserId(params[1]);
}

static cell_t GetClientSerialClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], true);
	return player ? player->serial : 0;
}

static cell_t GetClientFromSerialClient(IPluginContext *, const cell_t *params)
{
	return players.FromSerial(params[1]);
}

static cell_t GetClientNameClient(IPluginContext *ctx, const cell_t *params)
{
	auto player = GetPlayer(ctx, params[1], true);
	if (!player || params[3] <= 0)
		return 0;
	return ctx->StringToLocalUTF8(params[2], params[3], player->info.name, nullptr) == SP_ERROR_NONE;
}

REGISTER_NATIVES(clientPlayerNatives)
{
	{"IsLocalClientConnected",   IsLocalClientConnected},
	{"IsLocalClientInGame",      IsLocalClientInGame},
	{"IsClientConnectedClient",  IsClientConnectedClient},
	{"IsClientInGameClient",     IsClientInGameClient},
	{"IsFakeClientClient",       IsFakeClientClient},
	{"GetClientCountClient",     GetClientCountClient},
	{"GetClientUserIdClient",    GetClientUserIdClient},
	{"GetClientOfUserIdClient",  GetClientOfUserIdClient},
	{"GetClientSerialClient",    GetClientSerialClient},
	{"GetClientFromSerialClient", GetClientFromSerialClient},
	{"GetClientNameClient",      GetClientNameClient},
	{nullptr, nullptr},
};
} // namespace ClientPlayers
