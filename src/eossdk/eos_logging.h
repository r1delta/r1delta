//=============================================================================//
//
// Purpose: EOS SDK log messages on the console.
//
//=============================================================================//
#ifndef EOSSDK_EOS_LOGGING_H
#define EOSSDK_EOS_LOGGING_H

namespace eos
{

class Logging
{
public:
	static void Initialize();
	static void Shutdown();
};

} // namespace eos

#endif // EOSSDK_EOS_LOGGING_H
