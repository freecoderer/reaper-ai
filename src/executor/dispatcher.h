#pragma once

#include <chrono>

#include "commands/types.h"
#include "protocol/messages.h"

namespace rpos {

Response submit_and_wait(const Command& command, std::chrono::milliseconds timeout);
void dispatch_pending();

}  // namespace rpos
