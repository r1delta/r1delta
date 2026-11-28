//=============================================================================//
//
// Purpose: Prints prediction errors, which the client reports without
//          printing them.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/predictioncopy.h"
static void(*CPredictionCopy__ReportFieldsDiffer)(CPredictionCopy* thisptr, const datamap_t* pCurrentMap, const typedescription_t* pField, const char* pszFormat, ...);

// Bytes of the formatted difference, as the stock reporter.
constexpr size_t PREDICTION_ERROR_DATA_SIZE = 4096;

// Bytes of the embedded field path ("outer/inner/").
constexpr size_t PREDICTION_ERROR_PATH_SIZE = 1024;

//-----------------------------------------------------------------------------
// Purpose: prints "NN (entity)path/class::field - difference"
//-----------------------------------------------------------------------------
void CPredictionCopy::ReportFieldsDiffer(const datamap_t* pCurrentMap,
	const typedescription_t* pField, const char* pszFormat, ...)
{
	++m_nErrorCount;

	if (m_FieldCompareFunc)
		return;

	const char* pszFieldName = "empty";
	const char* pszClassName = "empty";

	if (pField)
	{
		pszFieldName = pField->fieldName ? pField->fieldName : "NULL";
		pszClassName = pCurrentMap && pCurrentMap->dataClassName ? pCurrentMap->dataClassName : "NULL";
	}

	char szData[PREDICTION_ERROR_DATA_SIZE];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szData, sizeof(szData), pszFormat, args);
	va_end(args);

	szData[strcspn(szData, "\n")] = '\0';

	char szPath[PREDICTION_ERROR_PATH_SIZE];
	size_t nPathLen = 0;
	szPath[0] = '\0';

	const typedescription_t* const* const ppStack = m_FieldStack.Base();

	for (int i = 0; i < m_FieldStack.Count(); i++)
	{
		const typedescription_t* const pStackField = ppStack[i];

		if (!pStackField || nPathLen >= sizeof(szPath) - 1)
			continue;

		const int nWritten = snprintf(szPath + nPathLen, sizeof(szPath) - nPathLen, "%s/",
			pStackField->fieldName ? pStackField->fieldName : "NULL");

		if (nWritten > 0)
		{
			nPathLen += size_t(nWritten);

			if (nPathLen > sizeof(szPath) - 1)
				nPathLen = sizeof(szPath) - 1;
		}
	}

	Msg(eDLL_T::NONE, "%2d (%d)%s%s::%s - %s\n", m_nErrorCount, m_nEntIndex,
		szPath, pszClassName, pszFieldName, szData);
}

DECLARE_HOOK(VPredictionError_CPredictionCopy__ReportFieldsDiffer, "client.dll + 0x25A870 : 4C 89 4C 24 20 56 57 B8 58 10 00 00 E8 ?? ?? ?? ?? 48 2B E0 FF 41 20", &CPredictionCopy__ReportFieldsDiffer, &CPredictionCopy::ReportFieldsDiffer);
