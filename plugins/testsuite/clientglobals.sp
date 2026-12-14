#pragma semicolon 1
#pragma newdecls required

#include <sourcemod>

// Run on a dedicated server, a listen server or a client on a remote server.
// Loading another copy while connected also exercises late pubvar binding.
int lastFrame = -1;
int frames;
int renderStarts;
float previousTime;

void CheckLimit(const char[] phase)
{
	if (MaxClientsClient != GetMaxClientsClient())
		SetFailState("Client limit out of sync at %s", phase);
	LogMessage("%s: server=%d client=%d", phase, MaxClients, MaxClientsClient);
}

public void OnPluginStart()
{
	CheckLimit("plugin start");
	if (IsDedicatedServer() && (MaxClientsClient != 0 || GetRealTimeClient() != 0.0
		|| GetGameTimeClient() != 0.0 || GetGameTickCountClient() != 0
		|| GetGameFrameTimeClient() != 0.0 || GetTickIntervalClient() != 0.0
		|| GetFrameCountClient() != 0 || GetAbsoluteFrameTimeClient() != 0.0
		|| GetInterpolationAmountClient() != 0.0 || GetSimTicksThisFrameClient() != 0
		|| GetNetworkProtocolClient() != 0 || GetNetworkBaseClient(500, 1) != 0
		|| GetTickedTimeClient() != 0.0 || GetEntityCountClient() != 0
		|| GetEntityCountClient(true) != 0 || GetHighestEntityIndexClient() != -1
		|| GetMaxEntitiesClient() != 0))
		SetFailState("Unexpected client state on a dedicated server");
}

public void OnMapInitClient(const char[] mapName)
{
	CheckLimit(mapName);
}

public void OnMapStartClient()
{
	CheckLimit("client map start");
	if (IsDedicatedServer() || MaxClientsClient <= 0)
		SetFailState("Invalid client map start");
	lastFrame = -1;
	frames = 0;
	renderStarts = 0;
}

public void OnFrameStageNotifyClient(ClientFrameStage stage)
{
	if (stage == ClientFrame_RenderStart)
		renderStarts++;
}

public void OnGameFrameClient()
{
	int frame = GetFrameCountClient();
	float time = GetTickedTimeClient();
	if (frame == lastFrame || time < previousTime || renderStarts == 0)
		SetFailState("Invalid client frame sequence");
	if (MaxClientsClient != GetMaxClientsClient() || MaxClientsClient <= 0)
		SetFailState("Client player limit mismatch");
	lastFrame = frame;
	previousTime = time;

	if (++frames == 30)
	{
		int limit = GetMaxEntitiesClient();
		int count = GetEntityCountClient();
		int highest = GetHighestEntityIndexClient();
		if (limit <= 0 || highest >= limit || count > limit || count > GetEntityCountClient(true))
			SetFailState("Inconsistent client entity list");
		if (GetTickIntervalClient() <= 0.0 || GetNetworkBaseClient(500, 1) != 400)
			SetFailState("Unexpected client tick settings");

		LogMessage("frame=%d tick=%d time=%f ticked=%f real=%f dt=%f abs=%f interval=%f",
			frame, GetGameTickCountClient(), GetGameTimeClient(), time, GetRealTimeClient(),
			GetGameFrameTimeClient(), GetAbsoluteFrameTimeClient(), GetTickIntervalClient());
		LogMessage("interp=%f sim=%d protocol=%d entities=%d/%d highest=%d",
			GetInterpolationAmountClient(), GetSimTicksThisFrameClient(), GetNetworkProtocolClient(),
			count, limit, highest);
	}
}

public void OnMapEndClient()
{
	CheckLimit("client map end");
}
