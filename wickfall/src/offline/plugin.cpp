// The C interface of the offline plugin, for Unity and anything else that can call
// a native library. One match must be used from one thread at a time.
#include <cstdint>
#include <exception>
#include <random>

#include "offline/offline_match.hpp"

#if defined(_WIN32)
#define WICKFALL_API extern "C" __declspec(dllexport)
#else
#define WICKFALL_API extern "C" __attribute__((visibility("default")))
#endif

// Raised whenever this interface or the messages change in an incompatible way.
WICKFALL_API std::int32_t wickfall_offline_version() { return 5; }

// Equal seeds and equal play give equal matches; 0 picks a seed. Null on failure.
WICKFALL_API void* wickfall_offline_start(const char* player_name, std::uint64_t seed) {
  try {
    while (seed == 0) seed = (std::uint64_t{std::random_device{}()} << 32) ^ std::random_device{}();
    return new wf::OfflineMatch(player_name != nullptr ? player_name : "Warden", seed);
  } catch (const std::exception&) {
    return nullptr;
  }
}

WICKFALL_API void wickfall_offline_send(void* match, const char* request_json) {
  try {
    if (match != nullptr && request_json != nullptr) static_cast<wf::OfflineMatch*>(match)->send(request_json);
  } catch (const std::exception&) {  // out of memory: nothing sensible to add, and it must not reach the caller
  }
}

WICKFALL_API void wickfall_offline_advance(void* match, std::int32_t milliseconds) {
  try {
    if (match != nullptr && milliseconds >= 0)
      static_cast<wf::OfflineMatch*>(match)->advance(wf::milliseconds(milliseconds));
  } catch (const std::exception&) {
  }
}

// The next message as UTF-8 JSON, or null. Valid until the next call for this match.
WICKFALL_API const char* wickfall_offline_receive(void* match) {
  const std::string* message = match != nullptr ? static_cast<wf::OfflineMatch*>(match)->receive() : nullptr;
  return message != nullptr ? message->c_str() : nullptr;
}

// The recorded match as a replay file, once it is over; null before. Valid as long as the match.
WICKFALL_API const char* wickfall_offline_replay(void* match, std::int32_t* size) {
  const std::string* file = match != nullptr ? &static_cast<wf::OfflineMatch*>(match)->replay() : nullptr;
  if (size == nullptr || file == nullptr || file->empty()) return nullptr;
  *size = static_cast<std::int32_t>(file->size());
  return file->data();
}

WICKFALL_API void wickfall_offline_stop(void* match) { delete static_cast<wf::OfflineMatch*>(match); }
