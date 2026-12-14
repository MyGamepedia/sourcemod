#pragma semicolon 1
#pragma newdecls required
#include <sourcemod>

int phase;
int starts;
int firstStart;

public void OnPluginStart()
{
    RequestFrameClient(Startup);
}

void Startup()
{
    if (IsDedicatedServer() || phase != 0)
        SetFailState("Unexpected client callback");
    phase = 1;
    LogMessage("Client callback ran after plugin start");
}

public void OnFrameStageNotifyClient(ClientFrameStage stage)
{
    if (stage == ClientFrame_Start)
        ++starts;
}

public void OnGameFrameClient()
{
    if (phase == 1)
    {
        phase = 2;
        RequestFrameClient(First, 12345);
        RequestFrameClient(Second);
    }
    else if (phase == 2 || phase == 3)
        SetFailState("Client requests missed the next frame");
}

void First(any data)
{
    if (phase != 2 || data != 12345)
        SetFailState("Unexpected order or payload");
    phase = 3;
    firstStart = starts;
    RequestFrameClient(Nested, -42);
}

void Second()
{
    if (phase != 3 || starts != firstStart)
        SetFailState("Requests did not run together in FIFO order");
    phase = 4;
}

void Nested(any data)
{
    if (phase != 4 || starts != firstStart + 1 || data != -42)
        SetFailState("Nested request did not wait exactly one frame");
    phase = 5;
    LogMessage("RequestFrameClient passed, stages %d -> %d", firstStart, starts);
}
