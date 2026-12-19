/**
 * vim: set ts=4 sw=4 tw=99 noet:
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

#include <stdio.h>
#include "sourcemod.h"
#include "sourcemm_api.h"
#include <sh_string.h>
#include "CoreConfig.h"
#include "Logger.h"
#include "sm_stringutil.h"
#include "PlayerManager.h"
#include "TimerSys.h"
#include <IGameConfigs.h>
#include "frame_hooks.h"
#include "logic_bridge.h"
#include "Content.h"
#include <IContentPaths.h>
#include "provider.h"
#include <amtl/os/am-shared-library.h>
#include <amtl/os/am-path.h>
#include <bridge/include/IExtensionBridge.h>
#include <bridge/include/IScriptManager.h>
#include <bridge/include/IProviderCallbacks.h>
#include <bridge/include/ILogger.h>

#if SOURCE_ENGINE == SE_BMS
#include "ClientPlayerManager.h"
#if defined PLATFORM_WINDOWS
#include "BinaryChecks.h"
static BinaryChecks s_BinaryChecks;
#endif
#include <deque>
#include <ienginevgui.h>
#include <cdll_int.h>
#include <iserver.h>
#endif

SH_DECL_HOOK6(IServerGameDLL, LevelInit, SH_NOATTRIB, false, bool, const char *, const char *, const char *, const char *, bool, bool);
SH_DECL_HOOK0_void(IServerGameDLL, LevelShutdown, SH_NOATTRIB, false);
SH_DECL_HOOK1_void(IServerGameDLL, GameFrame, SH_NOATTRIB, false, bool);
SH_DECL_HOOK1_void(IServerGameDLL, Think, SH_NOATTRIB, false, bool);
SH_DECL_HOOK1_void(IVEngineServer, ServerCommand, SH_NOATTRIB, false, const char *);
SH_DECL_HOOK0(IVEngineServer, GetMapEntitiesString, SH_NOATTRIB, 0, const char *);
#if SOURCE_ENGINE == SE_BMS
SH_DECL_HOOK1_void(IBaseClientDLL, LevelInitPreEntity, SH_NOATTRIB, false, const char *);
SH_DECL_HOOK0_void(IBaseClientDLL, LevelInitPostEntity, SH_NOATTRIB, false);
SH_DECL_HOOK0_void(IBaseClientDLL, LevelShutdown, SH_NOATTRIB, false);
SH_DECL_HOOK1_void(IBaseClientDLL, FrameStageNotify, SH_NOATTRIB, false, ClientFrameStage_t);
SH_DECL_MANUALHOOK0_void(EngineVGui_PostInit, 0, 0, 0);
SH_DECL_MANUALHOOK0_void(ServerGameDLL_PostInit, 0, 0, 0);
#endif

SourceModBase g_SourceMod;

SourceHook::String g_BaseDir;
SourceMod::ContentPaths g_Content;

class ExtensionContentPaths final : public SourceMod::IContentPaths
{
public:
	void ResolveRead(char *path) override { g_Content.ResolveRead(path); }
	bool PrepareWrite(char *path) override { return g_Content.PrepareWrite(path); }
	bool SharedPath(const char *local, char *shared) override { return g_Content.SharedPath(local, shared); }
};

static ExtensionContentPaths s_ExtensionContentPaths;
ISourcePawnEnvironment *g_pPawnEnv = NULL;
IdentityToken_t *g_pCoreIdent = NULL;
IForward *g_pOnMapInit = nullptr;
IForward *g_pOnMapEnd = nullptr;
#if SOURCE_ENGINE == SE_BMS
static IForward *s_OnMapInitClient = nullptr;
static IForward *s_OnMapStartClient = nullptr;
static IForward *s_OnMapEndClient = nullptr;
static IForward *s_OnFrameStageNotifyClient = nullptr;
static IForward *s_OnGameFrameClient = nullptr;
#endif
IGameConfig *g_pGameConf = NULL;
bool g_Loaded = false;
bool sm_show_debug_spew = false;
bool sm_disable_jit = false;
int jit_metadata_flags = JIT_DEBUG_DELETE_ON_EXIT | JIT_DEBUG_PERF_BASIC;
SMGlobalClass *SMGlobalClass::head = nullptr;

#ifdef PLATFORM_WINDOWS
ConVar sm_basepath("sm_basepath", "addons\\sourcemod", 0, "SourceMod base path (set via command line)");
#elif defined PLATFORM_LINUX || defined PLATFORM_APPLE
ConVar sm_basepath("sm_basepath", "addons/sourcemod", 0, "SourceMod base path (set via command line)");
#endif

SourceModBase::SourceModBase()
{
	m_IsMapLoading = false;
	m_IsInitialPluginLoad = false;
	m_DidInitialPluginLoad = false;
	m_EngineReady = false;
	m_PostInitHookId = 0;
	m_ExecPluginReload = false;
	m_GotBasePath = false;
}

ConfigResult SourceModBase::OnSourceModConfigChanged(const char *key, 
									  const char *value, 
									  ConfigSource source, 
									  char *error, 
									  size_t maxlength)
{
	if (strcasecmp(key, "BasePath") == 0)
	{
		if (source == ConfigSource_Console)
		{
			ke::SafeStrcpy(error, maxlength, "Cannot be set at runtime");
			return ConfigResult_Reject;
		}

		if (!m_GotBasePath)
		{
			ke::path::Format(m_SMBaseDir, sizeof(m_SMBaseDir), "%s/%s", g_BaseDir.c_str(), value);
			ke::path::Format(m_SMRelDir, sizeof(m_SMRelDir), value);

			m_GotBasePath = true;
		}

		return ConfigResult_Accept;
	}
	else if (strcasecmp(key, "DebugSpew") == 0)
	{
		sm_show_debug_spew = (strcasecmp(value, "yes") == 0) ? true : false;

		return ConfigResult_Accept;
	}
	else if (strcasecmp(key, "DisableJIT") == 0)
	{
		sm_disable_jit = (strcasecmp(value, "yes") == 0) ? true : false;

		logicore.SetJitEnabled(!sm_disable_jit);

		return ConfigResult_Accept;
	}
	else if (strcasecmp(key, "JITMetadata") == 0)
	{
		/* TODO: Support a comma-separated list of the flags */
		if (strcasecmp(value, "none") == 0) {
			jit_metadata_flags = 0;
		}
		else if (strcasecmp(value, "default") == 0) {
			jit_metadata_flags = JIT_DEBUG_DELETE_ON_EXIT | JIT_DEBUG_PERF_BASIC;
		}
		else if (strcasecmp(value, "perf") == 0) {
			jit_metadata_flags = JIT_DEBUG_PERF_BASIC;
		}
		else if (strcasecmp(value, "jitdump") == 0) {
			jit_metadata_flags = JIT_DEBUG_PERF_BASIC | JIT_DEBUG_PERF_JITDUMP;
		}
		else {
			ke::SafeStrcpy(error, maxlength, "Invalid value: must be \"none\", \"default\", \"perf\", or \"jitdump\"");
			return ConfigResult_Reject;
		}

		logicore.SetDebugMetadataFlags(jit_metadata_flags);

		return ConfigResult_Accept;
	}

	return ConfigResult_Ignore;
}

static bool sSourceModInitialized = false;

bool SourceModBase::InitializeSourceMod(char *error, size_t maxlength, bool late)
{
	m_IsMapLoading = false;
	m_IsInitialPluginLoad = false;
	m_DidInitialPluginLoad = false;
	m_EngineReady = false;
	m_PostInitHookId = 0;

	const char *gamepath = g_SMAPI->GetBaseDir();

	/* Store full path to game */
	g_BaseDir.assign(gamepath);

	/* Store name of game directory by itself */
	size_t len = strlen(gamepath);
	for (size_t i = len - 1; i < len; i--)
	{
		if (gamepath[i] == PLATFORM_SEP_CHAR)
		{
			ke::SafeStrcpy(m_ModDir, sizeof(m_ModDir), &gamepath[++i]);
			break;
		}
	}

	const char *basepath = icvar->GetCommandLineValue("sm_basepath");
	/* Set a custom base path if there is one. */
	if (basepath != NULL && basepath[0] != '\0')
	{
		m_GotBasePath = true;
	}
	/* Otherwise, use a default and keep the m_GotBasePath unlocked. */
	else
	{
		basepath = sm_basepath.GetDefault();
	}

	ke::path::Format(m_SMBaseDir, sizeof(m_SMBaseDir), "%s/%s", g_BaseDir.c_str(), basepath);
	ke::path::Format(m_SMRelDir, sizeof(m_SMRelDir), "%s", basepath);

#if SOURCE_ENGINE == SE_BMS && defined PLATFORM_WINDOWS
	if (!g_Content.Initialize(gamepath, &g_SourceMod))
	{
		ke::SafeStrcpy(error, maxlength, "Cannot determine the SourceMod installation directory");
		return false;
	}
	if (g_Content.Enabled())
	{
		for (const char *dir : {"data", "logs", "plugins", "extensions"})
		{
			char path[PLATFORM_MAX_PATH];
			BuildPath(Path_SM, path, sizeof(path), "%s", dir);
			if (!g_Content.PrepareDirectory(path))
			{
				ke::SafeSprintf(error, maxlength, "Cannot prepare %s (Windows error %lu)", path, GetLastError());
				return false;
			}
		}
	}
#endif

	if (!sCoreProviderImpl.LoadBridge(error, maxlength))
	{
		return false;
	}

	sCoreProviderImpl.InitializeBridge();

	/* There will always be a path by this point, since it was force-set above. */
	m_GotBasePath = true;

	sSourceModInitialized = true;

	/* Hook this now so we can detect startup without calling StartSourceMod() */
	SH_ADD_HOOK(IServerGameDLL, LevelInit, gamedll, SH_MEMBER(this, &SourceModBase::LevelInit), false);
	SH_ADD_HOOK(IVEngineServer, GetMapEntitiesString, engine, SH_MEMBER(this, &SourceModBase::GetMapEntitiesString), false);

	/* Only load if we're not late */
	if (!late)
	{
		StartSourceMod(false);
	}

	return true;
}

void SourceModBase::StartSourceMod(bool late)
{
	SH_ADD_HOOK(IServerGameDLL, LevelShutdown, gamedll, SH_MEMBER(this, &SourceModBase::LevelShutdown), false);
	SH_ADD_HOOK(IServerGameDLL, GameFrame, gamedll, SH_MEMBER(&g_Timers, &TimerSystem::GameFrame), false);

	enginePatch = SH_GET_CALLCLASS(engine);
	gamedllPatch = SH_GET_CALLCLASS(gamedll);

	/* Initialize CoreConfig to get the SourceMod base path properly - this parses core.cfg */
	g_CoreConfig.Initialize();
	if (g_Content.Enabled())
		sharesys->AddInterface(nullptr, &s_ExtensionContentPaths);

#if SOURCE_ENGINE == SE_BMS && defined PLATFORM_WINDOWS
	// Startup callbacks and .autoload files can load DLLs before the first SMX.
	if (g_Content.Enabled())
	{
		sCoreProviderImpl.startupBinaries = &s_BinaryChecks;
		s_BinaryChecks.BeforeLoad();
	}
#endif

	/* Notify! */
	SMGlobalClass *pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModStartup(false);
		pBase = pBase->m_pGlobalClassNext;
	}
	g_pGameConf = logicore.GetCoreGameConfig();

	sCoreProviderImpl.InitializeHooks();

	/* Notify! */
	pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModAllInitialized();
		pBase = pBase->m_pGlobalClassNext;
	}
	
#if SOURCE_ENGINE == SE_BMS
	InstallClientMapHooks(late);

	/* Gamedata is ready now; late loads have already missed PostInit. */
	if (!late)
	{
		InitializePostInitHook();
	}
#endif

	/* Notify! */
	pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModAllInitialized_Post();
		pBase = pBase->m_pGlobalClassNext;
	}

	/* Add us now... */
	sharesys->AddInterface(NULL, this);

	/* We're loaded! */
	g_Loaded = true;

	/* Initialize VSP stuff */
	if (vsp_interface != NULL)
	{
		g_SourceMod_Core.OnVSPListening(vsp_interface);
	}

	if (late)
	{
		/* We missed doing anythin gin this if we late-loaded. Sneak it in now. */
		AllPluginsLoaded();
	}

	/* If we want to autoload, do that now */
	const char *disabled = GetCoreConfigValue("DisableAutoUpdate");
	if (!g_Content.Enabled() && (disabled == NULL || strcasecmp(disabled, "yes") != 0))
	{
		extsys->LoadAutoExtension("updater.ext." PLATFORM_LIB_EXT);
	}

	SH_ADD_HOOK(IServerGameDLL, Think, gamedll, SH_MEMBER(logicore.callbacks, &IProviderCallbacks::OnThink), false);
}

static bool g_LevelEndBarrier = false;

void SourceModBase::LoadInitialPlugins()
{
	if (m_DidInitialPluginLoad)
	{
		return;
	}

	m_IsInitialPluginLoad = true;
	DoGlobalPluginLoads();
	m_IsInitialPluginLoad = false;
	m_DidInitialPluginLoad = true;
#if SOURCE_ENGINE == SE_BMS && defined PLATFORM_WINDOWS
	s_BinaryChecks.AfterLoad();
#endif
}

#if SOURCE_ENGINE == SE_BMS
struct ClientFrameAction
{
	Handle_t owner;
	funcid_t function;
	cell_t data;
};

// SourcePawn requests and client frame callbacks run on the main thread.
static std::deque<ClientFrameAction> s_ClientFrameActions;

void SourceModBase::RequestFrameClient(IPluginContext *context, funcid_t function, cell_t data)
{
	if (!m_ClientFrameStageHook)
		return;

	IPlugin *plugin = scripts->FindPluginByContext(context);
	if (plugin)
		s_ClientFrameActions.push_back({plugin->GetMyHandle(), function, data});
}

static void RunClientFrameActions()
{
	// Only consume the original batch. Callbacks can enqueue more work.
	size_t count = s_ClientFrameActions.size();
	while (count-- && !s_ClientFrameActions.empty())
	{
		ClientFrameAction action = s_ClientFrameActions.front();
		s_ClientFrameActions.pop_front();

		// A preceding callback may have unloaded the owner.
		IPlugin *plugin = scripts->FindPluginByHandle(action.owner, nullptr);
		if (!plugin || plugin->GetStatus() != Plugin_Running)
			continue;

		IPluginFunction *function = plugin->GetBaseContext()->GetFunctionById(action.function);
		if (function && function->IsRunnable())
		{
			function->PushCell(action.data);
			function->Execute(nullptr);
		}
	}
}

void SourceModBase::InstallClientMapHooks(bool late)
{
	if (!g_bClientInEnvironment)
		return;

	if (!g_pClientDLL)
	{
		logger->LogError("[SM] Could not acquire %s for client map forwards.", CLIENT_DLL_INTERFACE_VERSION);
		return;
	}

	m_ClientPreEntityHook = SH_ADD_HOOK(IBaseClientDLL, LevelInitPreEntity, g_pClientDLL,
	                                    SH_MEMBER(this, &SourceModBase::LevelInitPreEntityClient), false);
	m_ClientPostEntityHook = SH_ADD_HOOK(IBaseClientDLL, LevelInitPostEntity, g_pClientDLL,
	                                     SH_MEMBER(this, &SourceModBase::LevelInitPostEntityClient), true);
	m_ClientShutdownHook = SH_ADD_HOOK(IBaseClientDLL, LevelShutdown, g_pClientDLL,
	                                   SH_MEMBER(this, &SourceModBase::LevelShutdownClient), false);
	if (!m_ClientPreEntityHook || !m_ClientPostEntityHook || !m_ClientShutdownHook)
	{
		RemoveClientMapHooks();
		logger->LogError("[SM] Could not install client map hooks on %s.", CLIENT_DLL_INTERFACE_VERSION);
		return;
	}

	m_ClientFrameStageHook = SH_ADD_HOOK(IBaseClientDLL, FrameStageNotify, g_pClientDLL,
	                                     SH_MEMBER(this, &SourceModBase::FrameStageNotifyClient), true);
	if (!m_ClientFrameStageHook)
		logger->LogError("[SM] Could not hook client FrameStageNotify on %s.", CLIENT_DLL_INTERFACE_VERSION);
	if (!g_pClientGlobals)
		logger->LogError("[SM] Client globals unavailable. Client time and player limits will return zero.");
	if (!g_pClientEntityList)
		logger->LogError("[SM] Client entity list unavailable.");

	s_OnMapInitClient = forwardsys->CreateForward("OnMapInitClient", ET_Ignore, 1, nullptr, Param_String);
	s_OnMapStartClient = forwardsys->CreateForward("OnMapStartClient", ET_Ignore, 0, nullptr);
	s_OnMapEndClient = forwardsys->CreateForward("OnMapEndClient", ET_Ignore, 0, nullptr);
	s_OnFrameStageNotifyClient = forwardsys->CreateForward("OnFrameStageNotifyClient", ET_Ignore, 1, nullptr, Param_Cell);
	s_OnGameFrameClient = forwardsys->CreateForward("OnGameFrameClient", ET_Ignore, 0, nullptr);

	ClientPlayers::Initialize();
	if (late && g_pEngineClient && g_pEngineClient->IsInGame())
	{
		m_ClientMapState = ClientMapState::Running;
		ClientPlayers::BeginMap();
	}

	UpdateMaxClientsClient();
	if (IsClientMapRunning())
		ClientPlayers::Synchronize(true);
}

void SourceModBase::RemoveClientMapHooks()
{
	ClientPlayers::Shutdown();
	s_ClientFrameActions.clear();
	for (int *id : {&m_ClientPreEntityHook, &m_ClientPostEntityHook, &m_ClientShutdownHook, &m_ClientFrameStageHook})
	{
		if (*id)
		{
			SH_REMOVE_HOOK_ID(*id);
			*id = 0;
		}
	}

	for (IForward **forward : {&s_OnMapInitClient, &s_OnMapStartClient, &s_OnMapEndClient,
	                            &s_OnFrameStageNotifyClient, &s_OnGameFrameClient})
	{
		if (*forward)
		{
			forwardsys->ReleaseForward(*forward);
			*forward = nullptr;
		}
	}
}

void SourceModBase::LevelInitPreEntityClient(const char *mapName)
{
	ClientPlayers::BeginMap();
	m_ClientMapState = ClientMapState::Loading;
	m_LastClientFrame = -1;
	m_LastClientTick = -1;
	UpdateMaxClientsClient();

	// A remote connection never goes through the local server's LevelInit.
	if (!m_DidInitialPluginLoad)
		BootstrapEngine(false);

	s_OnMapInitClient->PushString(mapName ? mapName : "");
	s_OnMapInitClient->Execute();
}

void SourceModBase::LevelInitPostEntityClient()
{
	if (m_ClientMapState == ClientMapState::Loading)
	{
		m_ClientMapState = ClientMapState::Running;
		UpdateMaxClientsClient();
		ClientPlayers::Synchronize(true);
		s_OnMapStartClient->Execute();
#if defined PLATFORM_WINDOWS
		s_BinaryChecks.OnFirstMap();
#endif
	}
}

void SourceModBase::LevelShutdownClient()
{
	// Shutdown can also run before the first connection or after a failed load.
	if (m_ClientMapState != ClientMapState::None)
	{
		m_ClientMapState = ClientMapState::None;
		ClientPlayers::EndMap();
		UpdateMaxClientsClient();
		s_OnMapEndClient->Execute();
	}
}

void SourceModBase::UpdateMaxClientsClient()
{
	if (!g_pClientGlobals)
		return;

	// Mirror the engine even when it retains the previous limit after disconnect.
	const int limit = g_pClientGlobals->maxClients;
	if (limit == m_MaxClientsClient)
		return;

	ClientPlayers::SetLimit(limit);
	m_MaxClientsClient = limit;
	scripts->SyncMaxClientsClient(limit);
	g_Players.MaxPlayersChangedClient(limit);
}

void SourceModBase::FrameStageNotifyClient(ClientFrameStage_t stage)
{
	UpdateMaxClientsClient();
	if (stage == FRAME_START)
	{
#if defined PLATFORM_WINDOWS
		s_BinaryChecks.Poll();
#endif
		RunClientFrameActions();
	}

	if (m_ClientMapState == ClientMapState::None)
		return;

	if (IsClientMapRunning() && (stage == FRAME_NET_UPDATE_END || stage == FRAME_RENDER_START))
		ClientPlayers::Synchronize(stage == FRAME_NET_UPDATE_END);

	// Network updates and prediction can temporarily replace tickcount. Sample
	// the client clock once per rendered frame, with a fresh baseline per map.
	bool newFrame = stage == FRAME_RENDER_START && IsClientMapRunning();
	if (newFrame && g_pClientGlobals)
	{
		newFrame = m_LastClientFrame != g_pClientGlobals->framecount;
		if (newFrame)
		{
			m_LastClientFrame = g_pClientGlobals->framecount;
			int tick = g_pClientGlobals->tickcount;
			if (m_LastClientTick >= 0 && tick > m_LastClientTick && g_pClientGlobals->interval_per_tick > 0)
				m_ClientTickedTime += double(tick - m_LastClientTick) * g_pClientGlobals->interval_per_tick;
			m_LastClientTick = tick;
		}
	}

	if (s_OnFrameStageNotifyClient->GetFunctionCount())
	{
		s_OnFrameStageNotifyClient->PushCell(stage);
		s_OnFrameStageNotifyClient->Execute();
	}
	if (newFrame && IsClientMapRunning() && s_OnGameFrameClient->GetFunctionCount())
		s_OnGameFrameClient->Execute();
}

void SourceModBase::InitializePostInitHook()
{
	const char *offsetName = g_bIsDedicatedServer
	                        ? "CServerGameDLL::PostInit"
	                        : "EngineVGui::PostInit";

	int offset;
	if (!g_pGameConf->GetOffset(offsetName, &offset) || offset < 0)
	{
		logger->LogError("[SM] Missing %s offset; "
		                 "plugins will fall back to the first LevelInit.", offsetName);
		return;
	}

	if (g_bIsDedicatedServer)
	{
		SH_MANUALHOOK_RECONFIGURE(ServerGameDLL_PostInit, offset, 0, 0);
		m_PostInitHookId = SH_ADD_MANUALHOOK(ServerGameDLL_PostInit,
		                                   gamedll,
		                                   SH_MEMBER(this, &SourceModBase::PostInit_Post),
		                                   true);
	}
	else
	{
		IEngineVGui *engineVGui = reinterpret_cast<IEngineVGui *>(
			g_SMAPI->GetEngineFactory()(VENGINE_VGUI_VERSION, NULL));
		if (engineVGui == NULL)
		{
			logger->LogError("[SM] Could not acquire %s; "
			                 "plugins will fall back to the first LevelInit.",
			                 VENGINE_VGUI_VERSION);
			return;
		}

		SH_MANUALHOOK_RECONFIGURE(EngineVGui_PostInit, offset, 0, 0);
		m_PostInitHookId = SH_ADD_MANUALHOOK(EngineVGui_PostInit,
		                                   engineVGui,
		                                   SH_MEMBER(this, &SourceModBase::PostInit_Post),
		                                   true);
	}

	if (m_PostInitHookId == 0)
	{
		logger->LogError("[SM] Could not hook %s; "
		                 "plugins will fall back to the first LevelInit.", offsetName);
	}
}

void SourceModBase::RemovePostInitHook()
{
	if (m_PostInitHookId != 0)
	{
		SH_REMOVE_HOOK_ID(m_PostInitHookId);
		m_PostInitHookId = 0;
	}
}

void SourceModBase::BootstrapEngine(bool beforeValveRc)
{
	if (m_EngineReady)
	{
		return;
	}

	if (g_pIServer == NULL)
	{
		logger->LogError("[SM] IServer is unavailable; "
		                 "plugin bootstrap is deferred.");
		return;
	}

	int maxClients = g_pIServer->GetMaxClients();
	if (maxClients <= 0 || maxClients > SM_MAXPLAYERS)
	{
		logger->LogError("[SM] IServer returned invalid MaxClients value %d; "
		                 "plugin bootstrap is deferred.",
		                 maxClients);
		return;
	}

	g_Players.MaxPlayersChanged(maxClients);
	LoadInitialPlugins();

	m_EngineReady = true;
	scripts->NotifyEngineReady();
	g_CoreConfig.OnSourceModEngineReady(beforeValveRc);
}

void SourceModBase::PostInit_Post()
{
	BootstrapEngine(true);
	RemovePostInitHook();
	RETURN_META(MRES_IGNORED);
}
#endif

bool SourceModBase::LevelInit(char const *pMapName, char const *pMapEntities, char const *pOldLevel, char const *pLandmarkName, bool loadGame, bool background)
{
	/* Seed rand() globally per map */
	srand(time(NULL));
	
	g_Players.MaxPlayersChanged();

	/* If we're not loaded... */
	if (!g_Loaded)
	{
		/* Do all global initialization now */
		StartSourceMod(true);
	}

	m_IsMapLoading = true;
#if SOURCE_ENGINE == SE_BMS
	m_ExecPluginReload = g_bIsDedicatedServer;
#else
	m_ExecPluginReload = true;
#endif

	/* Notify! */
	SMGlobalClass *pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModLevelChange(pMapName);
		pBase = pBase->m_pGlobalClassNext;
	}

#if SOURCE_ENGINE == SE_BMS
	/* No startup hook should survive into map loading. */
	RemovePostInitHook();
	if (!m_DidInitialPluginLoad)
	{
		/* PostInit was unavailable or SourceMod itself was loaded too late. */
		BootstrapEngine(false);
	}
	else if (g_bIsDedicatedServer)
	{
		/* Keep the normal dedicated-server plugin refresh on map changes. */
		DoGlobalPluginLoads();
	}
#else
	DoGlobalPluginLoads();
#endif

	m_IsMapLoading = false;

	/* Notify! */
	pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModPluginsLoaded();
		pBase = pBase->m_pGlobalClassNext;
	}

	if (!g_pOnMapInit)
	{
		g_pOnMapInit = forwardsys->CreateForward("OnMapInit", ET_Ignore, 1, NULL, Param_String);
	}

	if (!g_pOnMapEnd)
	{
		g_pOnMapEnd = forwardsys->CreateForward("OnMapEnd", ET_Ignore, 0, NULL);
	}

	g_LevelEndBarrier = true;

	int parseError;
	size_t position;
	bool success = logicore.ParseEntityLumpString(pMapEntities, parseError, position);

	logicore.SetEntityLumpWritable(true);
	g_pOnMapInit->PushString(pMapName);
	g_pOnMapInit->Execute();
	logicore.SetEntityLumpWritable(false);

	if (!success)
	{
		logger->LogError("Map entity lump parsing for %s failed with error code %d on position %d", pMapName, parseError, position);
		RETURN_META_VALUE(MRES_IGNORED, true);
	}

	RETURN_META_VALUE_NEWPARAMS(MRES_HANDLED, true, &IServerGameDLL::LevelInit, (pMapName, logicore.GetEntityLumpString(), pOldLevel, pLandmarkName, loadGame, background));
}

const char *SourceModBase::GetMapEntitiesString()
{
	const char *pNewMapEntities = logicore.GetEntityLumpString();
	if (pNewMapEntities != nullptr)
	{
		RETURN_META_VALUE(MRES_SUPERCEDE, pNewMapEntities);
	}
	RETURN_META_VALUE(MRES_IGNORED, NULL);
}

void SourceModBase::LevelShutdown()
{
	if (g_LevelEndBarrier)
	{
		SMGlobalClass *next = SMGlobalClass::head;
		while (next)
		{
			next->OnSourceModLevelEnd();
			next = next->m_pGlobalClassNext;
		}
		
		g_pOnMapEnd->Execute();

		extsys->CallOnCoreMapEnd();

		g_Timers.RemoveMapChangeTimers();

		g_LevelEndBarrier = false;
	}

	g_OnMapStarted = false;

	if (m_ExecPluginReload)
	{
		scripts->RefreshAll();
		m_ExecPluginReload = false;
	}
}

bool SourceModBase::IsMapLoading() const
{
	return m_IsMapLoading;
}

bool SourceModBase::IsInitialPluginLoad() const
{
	return m_IsInitialPluginLoad;
}

bool SourceModBase::IsEngineReady() const
{
	return m_EngineReady;
}

void SourceModBase::DoGlobalPluginLoads()
{
	char config_path[PLATFORM_MAX_PATH];
	char plugins_path[PLATFORM_MAX_PATH];

	BuildPath(Path_SM, config_path, 
		sizeof(config_path),
		"configs/plugin_settings.cfg");
	g_Content.ResolveRead(config_path);
	BuildPath(Path_SM, plugins_path,
		sizeof(plugins_path),
		"plugins");

	/* Load any auto extensions */
	extsys->TryAutoload();

	/* Fire the extensions ready message */
	g_SMAPI->MetaFactory(SOURCEMOD_NOTICE_EXTENSIONS, NULL, NULL);

	/* Load any game extension */
	const char *game_ext;
	if ((game_ext = g_pGameConf->GetKeyValue("GameExtension")) != NULL)
	{
		char path[PLATFORM_MAX_PATH];
		ke::SafeSprintf(path, sizeof(path), "%s.ext." PLATFORM_LIB_EXT, game_ext);
		extsys->LoadAutoExtension(path);
	}

	scripts->LoadAll(config_path, plugins_path);
}

size_t SourceModBase::BuildPath(PathType type, char *buffer, size_t maxlength, const char *format, ...)
{
	char _buffer[PLATFORM_MAX_PATH];
	va_list ap;

	va_start(ap, format);
	vsnprintf(_buffer, PLATFORM_MAX_PATH, format, ap);
	va_end(ap);

	/* If we get a "file://" notation, strip off the file:// part so we're left 
	 * with an absolute path.  Note that the absolute path gets returned, so 
	 * usage with relative paths here is completely invalid.
	 */
	if (type != Path_SM_Rel && strncmp(_buffer, "file://", 7) == 0)
	{
		return ke::path::Format(buffer, maxlength, "%s", &_buffer[7]);
	}

	const char *base = NULL;
	if (type == Path_Game)
	{
		base = GetGamePath();
	}
	else if (type == Path_SM)
	{
		base = GetSourceModPath();
	}
	else if (type == Path_SM_Rel)
	{
		base = m_SMRelDir;
	}

	if (base)
	{
		return ke::path::Format(buffer, maxlength, "%s/%s", base, _buffer);
	}
	else
	{
		return ke::path::Format(buffer, maxlength, "%s", _buffer);
	}
}

void SourceModBase::CloseSourceMod()
{
#if SOURCE_ENGINE == SE_BMS && defined PLATFORM_WINDOWS
	sCoreProviderImpl.startupBinaries = nullptr;
	s_BinaryChecks.Shutdown();
#endif
	if (!sSourceModInitialized)
		return;

	SH_REMOVE_HOOK(IServerGameDLL, LevelInit, gamedll, SH_MEMBER(this, &SourceModBase::LevelInit), false);
	SH_REMOVE_HOOK(IVEngineServer, GetMapEntitiesString, engine, SH_MEMBER(this, &SourceModBase::GetMapEntitiesString), false);

#if SOURCE_ENGINE == SE_BMS
	RemovePostInitHook();
#endif

	if (g_Loaded)
	{
#if SOURCE_ENGINE == SE_BMS
		LevelShutdownClient();
		RemoveClientMapHooks();
#endif
		/* Force a level end */
		LevelShutdown();
		ShutdownServices();
	}

	/* Rest In Peace */
	sCoreProviderImpl.ShutdownBridge();

	g_pPawnEnv = NULL;
}

void SourceModBase::ShutdownServices()
{
	/* Unload plugins */
	scripts->Shutdown();

	/* Unload extensions */
	extsys->Shutdown();

	if (g_pOnMapInit)
	{
		forwardsys->ReleaseForward(g_pOnMapInit);
		g_pOnMapInit = nullptr;
	}

	if (g_pOnMapEnd)
	{
		forwardsys->ReleaseForward(g_pOnMapEnd);
		g_pOnMapEnd = nullptr;
	}

	/* Notify! */
	SMGlobalClass *pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModShutdown();
		pBase = pBase->m_pGlobalClassNext;
	}

	sCoreProviderImpl.ShutdownHooks();

	/* Notify! */
	pBase = SMGlobalClass::head;
	while (pBase)
	{
		pBase->OnSourceModAllShutdown();
		pBase = pBase->m_pGlobalClassNext;
	}

	if (enginePatch)
	{
		SH_RELEASE_CALLCLASS(enginePatch);
		enginePatch = NULL;
	}

	if (gamedllPatch)
	{
		SH_RELEASE_CALLCLASS(gamedllPatch);
		gamedllPatch = NULL;
	}

	SH_REMOVE_HOOK(IServerGameDLL, LevelShutdown, gamedll, SH_MEMBER(this, &SourceModBase::LevelShutdown), false);
	SH_REMOVE_HOOK(IServerGameDLL, GameFrame, gamedll, SH_MEMBER(&g_Timers, &TimerSystem::GameFrame), false);
	SH_REMOVE_HOOK(IServerGameDLL, Think, gamedll, SH_MEMBER(logicore.callbacks, &IProviderCallbacks::OnThink), false);
}

void SourceModBase::LogMessage(IExtension *pExt, const char *format, ...)
{
	IExtensionInterface *pAPI = pExt->GetAPI();
	const char *tag = pAPI->GetExtensionTag();
	char buffer[2048];
	va_list ap;

	va_start(ap, format);
	vsnprintf(buffer, sizeof(buffer), format, ap);
	va_end(ap);

	if (tag)
	{
		logger->LogMessage("[%s] %s", tag, buffer);
	} else {
		logger->LogMessage("%s", buffer);
	}
}

void SourceModBase::LogError(IExtension *pExt, const char *format, ...)
{
	IExtensionInterface *pAPI = pExt->GetAPI();
	const char *tag = pAPI->GetExtensionTag();
	char buffer[2048];
	va_list ap;

	va_start(ap, format);
	vsnprintf(buffer, sizeof(buffer), format, ap);
	va_end(ap);

	if (tag)
	{
		logger->LogError("[%s] %s", tag, buffer);
	} else {
		logger->LogError("%s", buffer);
	}
}

size_t SourceModBase::FormatString(char *buffer, size_t maxlength, IPluginContext *pContext, const cell_t *params, unsigned int param)
{
	char *fmt;

	pContext->LocalToString(params[param], &fmt);

	int lparam = ++param;

	return logicore.atcprintf(buffer, maxlength, fmt, pContext, params, &lparam);
}

const char *SourceModBase::GetSourceModPath() const
{
	return m_SMBaseDir;
}

const char *SourceModBase::GetGamePath() const
{
	return g_BaseDir.c_str();
}

unsigned int SourceModBase::SetGlobalTarget(unsigned int index)
{
	unsigned int old = m_target;
	m_target = index;
	return old;
}

unsigned int SourceModBase::GetGlobalTarget() const
{
	return m_target;
}

void *SourceModBase::CreateDataPack()
{
	return nullptr;
}

void SourceModBase::FreeDataPack(void *pack)
{
	return;
}

Handle_t SourceModBase::GetDataPackHandleType(bool readonly)
{
	return 0;
}

const char *SourceModBase::GetGameFolderName() const
{
	return m_ModDir;
}

ISourcePawnEngine *SourceModBase::GetScriptingEngine()
{
	return g_pPawnEnv;
}

IVirtualMachine *SourceModBase::GetScriptingVM()
{
	return NULL;
}

void SourceModBase::AllPluginsLoaded()
{
	if (!g_Loaded)
	{
		return;
	}

	/*
	 * Extensions may have been initialized at PostInit before
	 * deferred MetaMod plugins existed. Give those plugins the normal
	 * discovery notification once MetaMod completes its real initial load.
	 */
	g_SMAPI->MetaFactory(SOURCEMOD_NOTICE_EXTENSIONS, NULL, NULL);

	SMGlobalClass *base = SMGlobalClass::head;
	while (base)
	{
		base->OnSourceModGameInitialized();
		base = base->m_pGlobalClassNext;
	}
}

time_t SourceModBase::GetAdjustedTime()
{
	return ::GetAdjustedTime();
}

void SourceModBase::AddGameFrameHook(GAME_FRAME_HOOK hook)
{
	m_frame_hooks.push_back(hook);
}

void SourceModBase::RemoveGameFrameHook(GAME_FRAME_HOOK hook)
{
	for (size_t i = 0; i < m_frame_hooks.size(); i++)
	{
		if (m_frame_hooks[i] == hook)
		{
			m_frame_hooks.erase(m_frame_hooks.iterAt(i));
			return;
		}
	}
}

void SourceModBase::ProcessGameFrameHooks(bool simulating)
{
	if (m_frame_hooks.size() == 0)
	{
		return;
	}

	for (size_t i = 0; i < m_frame_hooks.size(); i++)
	{
		m_frame_hooks[i](simulating);
	}
}

size_t SourceModBase::Format(char *buffer, size_t maxlength, const char *fmt, ...)
{
	size_t len;
	va_list ap;

	va_start(ap, fmt);
	len = FormatArgs(buffer, maxlength, fmt, ap);
	va_end(ap);

	return len;
}

size_t SourceModBase::FormatArgs(char *buffer,
								 size_t maxlength,
								 const char *fmt,
								 va_list ap)
{
	return ke::SafeVsprintf(buffer, maxlength, fmt, ap);
}

void SourceModBase::AddFrameAction(FRAMEACTION fn, void *data)
{
	::AddFrameAction(FrameAction(fn, data));
}

const char *SourceModBase::GetCoreConfigValue(const char *key)
{
	return g_CoreConfig.GetCoreConfigValue(key);
}

int SourceModBase::GetPluginId()
{
	return g_PLID;
}

int SourceModBase::GetShApiVersion()
{
	int api, impl;
	g_SMAPI->GetShVersions(api, impl);

	return api;
}

bool SourceModBase::IsClientMapRunning() const
{
#if SOURCE_ENGINE == SE_BMS
	return m_ClientMapState == ClientMapState::Running;
#else
	return false;
#endif
}

bool SourceModBase::IsMapRunning()
{
	return g_OnMapStarted;
}

class ConVarRegistrar :
	public IConCommandBaseAccessor,
	public SMGlobalClass
{
public:
	void OnSourceModStartup(bool late) override
	{
#if SOURCE_ENGINE >= SE_ORANGEBOX
		g_pCVar = icvar;
#endif
		CONVAR_REGISTER(this);
	}

	bool RegisterConCommandBase(ConCommandBase *pCommand) override
	{
		META_REGCVAR(pCommand);

		// Override values of convars created by SourceMod convar manager if
		// specified on command line.
		const char *cmdLineValue = icvar->GetCommandLineValue(pCommand->GetName());
		if (cmdLineValue && !pCommand->IsCommand())
			static_cast<ConVar *>(pCommand)->SetValue(cmdLineValue);

		return true;
	}
} sConVarRegistrar;
