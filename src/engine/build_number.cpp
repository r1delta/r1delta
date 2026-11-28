//=============================================================================//
//
// Purpose: The engine's build number string, see engine/build_number.h.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/build_number.h"

#include <ctime>

// The count starts here, 2023-12-01 00:00 UTC (as _mkgmtime reads tm).
constexpr int BUILD_NUMBER_EPOCH_YEAR = 2023;
constexpr int BUILD_NUMBER_EPOCH_MONTH = 12;
constexpr int BUILD_NUMBER_EPOCH_DAY = 1;
constexpr int BUILD_NUMBER_SECONDS_PER_DAY = 86400;

// The label fits the 260 bytes the demo header holds with room to spare.
constexpr size_t BUILD_NUMBER_LABEL_SIZE = 64;

//-----------------------------------------------------------------------------
// Purpose: replacement of the engine's build label getter: the day count
//          since 2023-12-01, computed once per process
// Output : "R1DMP_PC_BUILD_<days>", " (DEBUG)" appended in debug builds
//-----------------------------------------------------------------------------
const char* GetEngineBuildLabel(void)
{
	static const std::array<char, BUILD_NUMBER_LABEL_SIZE> s_szLabel = []()
	{
		std::tm epoch = {};
		epoch.tm_year = BUILD_NUMBER_EPOCH_YEAR - 1900;
		epoch.tm_mon = BUILD_NUMBER_EPOCH_MONTH - 1;
		epoch.tm_mday = BUILD_NUMBER_EPOCH_DAY;

		const std::time_t nEpoch = _mkgmtime(&epoch);
		const int nDays = static_cast<int>(std::difftime(std::time(nullptr), nEpoch) / BUILD_NUMBER_SECONDS_PER_DAY);

		std::array<char, BUILD_NUMBER_LABEL_SIZE> szLabel = {};
#ifdef _DEBUG
		snprintf(szLabel.data(), szLabel.size(), "R1DMP_PC_BUILD_%d (DEBUG)", nDays);
#else
		snprintf(szLabel.data(), szLabel.size(), "R1DMP_PC_BUILD_%d", nDays);
#endif // _DEBUG
		return szLabel;
	}();

	return s_szLabel.data();
}

static decltype(&GetEngineBuildLabel) v_GetEngineBuildLabel;
DECLARE_HOOK(GetEngineBuildLabel, "engine.dll + 0x1C6250 : 48 83 EC 28 80 3D ?? ?? ?? ?? 00 75 22",
	&v_GetEngineBuildLabel, &GetEngineBuildLabel);
