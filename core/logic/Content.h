#pragma once

#include "common_logic.h"
#include <bridge/include/CoreProvider.h>
#include <bridge/include/ContentPaths.h>
#include <ILibrarySys.h>

SourceMod::IDirectory *OpenContentDirectory(const char *local);
