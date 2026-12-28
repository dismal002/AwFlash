// Information commands for the registered modules.
#pragma once

#include <string>

#include "plugins.h"

// Prints type/name/version/copyright, two interface queries and the table status.
// encodeOps adds the two operations of the encode module (one is a stub).
void printModuleInfo(const ModuleEntry& m, bool encodeOps);

// loader-info: printLoaderInfo.
void printLoaderInfo(const ModuleEntry& m);
