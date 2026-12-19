#pragma semicolon 1
#pragma newdecls required

#include <sourcemod>

// Load locally in the main menu or while connected to a remote server.
public void OnSourceModEngineReady()
{
	RequestFrameClient(TestLocalCommands);
}

public void TestLocalCommands()
{
	char output[512];
	ExecuteLocalClientCommandEx(output, sizeof(output), "echo sm_local_%d", 42);
	if (StrContains(output, "sm_local_42") == -1)
		SetFailState("Missing immediate echo output: [%s]", output);

	char small[5];
	ExecuteLocalClientCommandEx(small, sizeof(small), "echo abcdef");
	if (!StrEqual(small, "abcd"))
		SetFailState("Unexpected truncated output: [%s]", small);

	char empty[1];
	ExecuteLocalClientCommandEx(empty, sizeof(empty), "echo test");
	if (empty[0] != 0)
		SetFailState("Expected a null terminator");

	// With client filtering enabled the first echo may be rejected.
	ExecuteLocalClientCommand("echo sm_filtered_%d", 42);
	ExecuteLocalClientCommandUnrestricted("echo sm_unrestricted_%d", 42);
	LogMessage("Local console capture passed. Check the queued echoes next frame.");
}

// Optional manual test on a server that provides the sm_help command.
// Do not send any commands to a server automatically when the plugin loads.
public void TestServerCommand()
{
	ExecuteLocalServerCommand("sm_help %d", 1);
}
