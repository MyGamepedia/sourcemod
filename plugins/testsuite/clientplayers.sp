#pragma semicolon 1
#pragma newdecls required

#include <sourcemod>

// Test with a new game, a save load, a remote connection and a bot reconnect.
// Late loading is supported. The plugin logs state and never changes the game.
int serials[256];
int userids[256];
bool confirmed[256];
bool active[256];

public void OnPluginStart()
{
	if (IsDedicatedServer() && (IsLocalClientConnected() || IsLocalClientInGame() || GetClientCountClient(false)))
		SetFailState("Unexpected local players on dedicated server");
	if (GetClientFromSerialClient(0) || GetClientOfUserIdClient(-1))
		SetFailState("Invalid client handle resolved");
}

void Check(int client, const char[] phase)
{
	if (client < 1 || client > MaxClientsClient || !IsClientConnectedClient(client))
		SetFailState("%s: invalid slot %d", phase, client);

	int userid = GetClientUserIdClient(client);
	int serial = GetClientSerialClient(client);
	if (!serial || GetClientOfUserIdClient(userid) != client || GetClientFromSerialClient(serial) != client)
		SetFailState("%s: lookup failed for %d", phase, client);
	if (serials[client] && (serials[client] != serial || userids[client] != userid))
		SetFailState("%s: identity changed before disconnect for %d", phase, client);
	serials[client] = serial;
	userids[client] = userid;

	char name[MAX_NAME_LENGTH];
	if (!GetClientNameClient(client, name, sizeof(name)))
		SetFailState("%s: failed to get name", phase);
	LogMessage("%s slot=%d userid=%d serial=%d name=%s bot=%d active=%d", phase, client,
		userid, serial, name, IsFakeClientClient(client), IsClientInGameClient(client));
}

public void OnClientConnectClient(int client)
{
	if (serials[client] || IsClientInGameClient(client))
		SetFailState("Duplicate or already active connection");
	Check(client, "connect");
}

public void OnClientConnectedClient(int client)
{
	if (confirmed[client] || IsClientInGameClient(client))
		SetFailState("Invalid confirmation");
	Check(client, "connected");
	confirmed[client] = true;
}

public void OnClientPutInServerClient(int client)
{
	if (active[client] || !IsClientInGameClient(client))
		SetFailState("Duplicate or inactive player");
	Check(client, "put in server");
	active[client] = true;
}

public void OnClientInfoChangedClient(int client)
{
	Check(client, "info changed");
}

public void OnClientDisconnectClient(int client)
{
	Check(client, "disconnect");
	if (active[client] != IsClientInGameClient(client))
		SetFailState("In-game state changed during disconnect");
}

public void OnClientDisconnectClient_Post(int client)
{
	if (!serials[client] || IsClientConnectedClient(client) || IsClientInGameClient(client)
		|| GetClientFromSerialClient(serials[client]) || GetClientOfUserIdClient(userids[client]))
		SetFailState("Slot %d was not invalidated", client);
	LogMessage("disconnect post slot=%d expired=%d", client, serials[client]);
	serials[client] = 0;
	confirmed[client] = active[client] = false;
}

public void OnMapStartClient()
{
	int total, inGame;
	for (int client = 1; client <= MaxClientsClient; client++)
	{
		if (!IsClientConnectedClient(client))
			continue;
		Check(client, "snapshot");
		total++;
		active[client] = IsClientInGameClient(client);
		if (active[client])
			inGame++;
	}
	if (GetClientCountClient(false) != total || GetClientCountClient() != inGame)
		SetFailState("Snapshot count mismatch");
	LogMessage("Map start: connected=%d inGame=%d slots=%d active=%d",
		IsLocalClientConnected(), IsLocalClientInGame(), total, inGame);
}

public void OnMapEndClient()
{
	if (GetClientCountClient(false) || GetClientCountClient())
		SetFailState("Map ended with stale slots");
}
