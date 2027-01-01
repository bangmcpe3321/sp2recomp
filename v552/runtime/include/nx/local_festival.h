// Explicit local festival delivery, separate from network/account initialization.
#pragma once
#include <nx/cpu.h>
#include <string>
#include <vector>

namespace nx {
bool local_festival_enabled();
// Returns false only when the local mode is disabled; failures never fall through to network delivery.
bool local_festival_read(CPU& c);
// Called after the original guest function has returned old names to its pool.
bool local_festival_list(CPU& c, uint64_t list, uint64_t directory, uint64_t vtable);
bool read_local_bcat_file(const std::string& directory, const std::string& name,
                           std::vector<uint8_t>& bytes);
bool list_local_bcat_files(const std::string& directory, std::vector<std::string>& names);
}
