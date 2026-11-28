//=============================================================================//
//
// Purpose: Global lock held around every EOS SDK call.
//
//=============================================================================//
#ifndef EOSSDK_EOS_THREADING_H
#define EOSSDK_EOS_THREADING_H

#include <mutex>

namespace eos
{

// Provides a global mutex that must be held while invoking any EOS SDK API.
std::recursive_mutex& GetSdkMutex();

using SdkLock = std::lock_guard<std::recursive_mutex>;

} // namespace eos

#endif // EOSSDK_EOS_THREADING_H
