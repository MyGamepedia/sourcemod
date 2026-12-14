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

#pragma once

#include <bitset>
#include <cstring>
#include <cdll_int.h>

// One slot in the local engine's view of the server. No server edicts or
// IClientEntity pointers are retained across network updates.
struct CClientPlayer
{
	enum class State { Empty, Connecting, Connected, InGame };
	State state = State::Empty;
	player_info_t info{};
	int serial = 0;
	int retiredUserId = -1;

	bool IsConnected() const { return state != State::Empty; }
	bool IsInGame() const { return state == State::InGame; }
};

// The event stream and userinfo are independent. Keep transitions here so
// initial snapshots, normal joins and save restores use the same ordering.
class ClientPlayerManager
{
public:
	enum class Event { Connect, Connected, PutInServer, InfoChanged, Disconnect, DisconnectPost, Count };
	using Notify = void (*)(Event event, int client);

	explicit ClientPlayerManager(Notify notify) : notify_(notify) {}

	int Limit() const { return limit_; }
	const CClientPlayer *Get(int client) const
	{
		return client > 0 && client <= limit_ ? &players_[client] : nullptr;
	}

	int Count(bool inGameOnly) const
	{
		int count = 0;
		for (int i = 1; i <= limit_; i++)
			count += inGameOnly ? players_[i].IsInGame() : players_[i].IsConnected();
		return count;
	}

	int FromUserId(int userid) const
	{
		for (int i = 1; i <= limit_; i++)
		{
			if (players_[i].IsConnected() && players_[i].info.userID == userid)
				return i;
		}
		return 0;
	}

	int FromSerial(int serial) const
	{
		int client = serial & 0xff;
		auto player = Get(client);
		return player && player->serial == serial ? client : 0;
	}

	void SetLimit(int limit)
	{
		if (limit < 0 || limit > ABSOLUTE_PLAYER_LIMIT)
			limit = 0;
		// The old indices must remain accessible during both disconnect forwards.
		for (int i = limit + 1; i <= limit_; i++)
		{
			Disconnect(i);
			players_[i] = {};
		}
		limit_ = limit;
	}

	void Reset()
	{
		for (int i = 1; i <= limit_; i++)
		{
			Disconnect(i);
			players_[i] = {};
		}
		activated_.reset();
	}

	void Connect(int client, const player_info_t &info)
	{
		if (!Get(client) || !ValidUserId(info.userID))
			return;
		auto &player = players_[client];
		if (player.IsConnected() && player.info.userID == info.userID)
			return;
		Disconnect(client);
		if (player.retiredUserId == info.userID)
			player.retiredUserId = -1;
		player.info = info;
		player.info.name[sizeof(player.info.name) - 1] = '\0';
		player.state = CClientPlayer::State::Connecting;
		// Keep the generation across maps. Zero is never a valid serial.
		static_assert(ABSOLUTE_PLAYER_LIMIT <= 255, "Serial reserves eight slot bits");
		generation_ = (generation_ + 1) & 0x7fffff;
		player.serial = (generation_ << 8) | client;
		notify_(Event::Connect, client);
	}

	void Activate(int userid)
	{
		if (ValidUserId(userid))
			activated_.set(userid);
	}

	void Leave(int userid)
	{
		if (!ValidUserId(userid))
			return;
		activated_.reset(userid);
		int client = FromUserId(userid);
		if (client)
			Disconnect(client);
	}

	void Update(int client, const player_info_t *info, bool activeFallback)
	{
		if (!Get(client))
			return;
		auto &player = players_[client];
		if (!info || !ValidUserId(info->userID))
		{
			// A connect notification can precede the first table entry.
			if (player.state != CClientPlayer::State::Connecting)
				Disconnect(client);
			player.retiredUserId = -1;
			return;
		}

		// A stale network snapshot must not resurrect a departed player.
		if (player.retiredUserId == info->userID)
			return;
		if (!player.IsConnected() || player.info.userID != info->userID)
			Connect(client, *info);

		player.retiredUserId = -1;
		bool changed = InfoChanged(player.info, *info);
		player.info = *info;
		player.info.name[sizeof(player.info.name) - 1] = '\0';
		if (player.state == CClientPlayer::State::Connecting)
		{
			player.state = CClientPlayer::State::Connected;
			notify_(Event::Connected, client);
		}
		else if (changed)
		{
			notify_(Event::InfoChanged, client);
		}

		bool activated = activated_.test(info->userID);
		activated_.reset(info->userID);
		if (!player.IsInGame() && (activated || activeFallback))
		{
			player.state = CClientPlayer::State::InGame;
			notify_(Event::PutInServer, client);
		}
	}

private:
	static bool ValidUserId(int id) { return id >= 0 && id <= 0xffff; }

	static bool InfoChanged(const player_info_t &a, const player_info_t &b)
	{
		// Ignore struct padding and unused bytes after a string terminator.
		return strncmp(a.name, b.name, sizeof(a.name) - 1) != 0 ||
		       strncmp(a.guid, b.guid, sizeof(a.guid)) != 0 ||
		       strncmp(a.friendsName, b.friendsName, sizeof(a.friendsName)) != 0 ||
		       a.friendsID != b.friendsID || a.fakeplayer != b.fakeplayer ||
		       a.ishltv != b.ishltv || a.filesDownloaded != b.filesDownloaded ||
#if defined(REPLAY_ENABLED)
		       a.isreplay != b.isreplay ||
#endif
		       memcmp(a.customFiles, b.customFiles, sizeof(a.customFiles)) != 0;
	}

	void Disconnect(int client)
	{
		auto &player = players_[client];
		if (!player.IsConnected())
			return;
		int userid = player.info.userID;
		notify_(Event::Disconnect, client);
		activated_.reset(userid);
		player = {};
		player.retiredUserId = userid;
		notify_(Event::DisconnectPost, client);
	}

	Notify notify_;
	CClientPlayer players_[ABSOLUTE_PLAYER_LIMIT + 1];
	std::bitset<65536> activated_;
	int limit_ = 0;
	int generation_ = 0;
};

namespace ClientPlayers
{
	void Initialize();
	void Shutdown();
	void RestoreListeners();
	void BeginMap();
	void EndMap();
	void SetLimit(int limit);
	void Synchronize(bool snapshot);
}
