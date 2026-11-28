//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Source rigid affine transforms used by vehicle physics.
//
//===========================================================================//
#include "core/stdafx.h"
#include "mathlib/mathlib.h"
#include "mathlib/ssemath.h"
#include <emmintrin.h>

// A rigid transform inverse: transpose rotation, then transform translation.
// This is not a general inverse of a scaled or sheared matrix.
void MatrixInvert(const matrix3x4_t& in, matrix3x4_t& out)
{
	if (&in == &out)
	{
		V_swap(out[0][1], out[1][0]);
		V_swap(out[0][2], out[2][0]);
		V_swap(out[1][2], out[2][1]);
	}
	else
	{
		out[0][0] = in[0][0];
		out[0][1] = in[1][0];
		out[0][2] = in[2][0];
		out[1][0] = in[0][1];
		out[1][1] = in[1][1];
		out[1][2] = in[2][1];
		out[2][0] = in[0][2];
		out[2][1] = in[1][2];
		out[2][2] = in[2][2];
	}

	const float translation[3] = { in[0][3], in[1][3], in[2][3] };
	out[0][3] = -DotProduct(translation, out[0]);
	out[1][3] = -DotProduct(translation, out[1]);
	out[2][3] = -DotProduct(translation, out[2]);
}

void ConcatTransforms(const matrix3x4_t& in1, const matrix3x4_t& in2, matrix3x4_t& out)
{
	const fltx4 lastMask = _mm_castsi128_ps(_mm_set_epi32(-1, 0, 0, 0));
	const fltx4 rowA0 = LoadUnalignedSIMD(in1.m_flMatVal[0]);
	const fltx4 rowA1 = LoadUnalignedSIMD(in1.m_flMatVal[1]);
	const fltx4 rowA2 = LoadUnalignedSIMD(in1.m_flMatVal[2]);
	const fltx4 rowB0 = LoadUnalignedSIMD(in2.m_flMatVal[0]);
	const fltx4 rowB1 = LoadUnalignedSIMD(in2.m_flMatVal[1]);
	const fltx4 rowB2 = LoadUnalignedSIMD(in2.m_flMatVal[2]);

	// Load both inputs before writing: either input may alias the output.
	const fltx4 out0 = AddSIMD(MulSIMD(SplatXSIMD(rowA0), rowB0),
		AddSIMD(MulSIMD(SplatYSIMD(rowA0), rowB1), MulSIMD(SplatZSIMD(rowA0), rowB2)));
	const fltx4 out1 = AddSIMD(MulSIMD(SplatXSIMD(rowA1), rowB0),
		AddSIMD(MulSIMD(SplatYSIMD(rowA1), rowB1), MulSIMD(SplatZSIMD(rowA1), rowB2)));
	const fltx4 out2 = AddSIMD(MulSIMD(SplatXSIMD(rowA2), rowB0),
		AddSIMD(MulSIMD(SplatYSIMD(rowA2), rowB1), MulSIMD(SplatZSIMD(rowA2), rowB2)));
	StoreUnalignedSIMD(out.m_flMatVal[0], AddSIMD(out0, AndSIMD(rowA0, lastMask)));
	StoreUnalignedSIMD(out.m_flMatVal[1], AddSIMD(out1, AndSIMD(rowA1, lastMask)));
	StoreUnalignedSIMD(out.m_flMatVal[2], AddSIMD(out2, AndSIMD(rowA2, lastMask)));
}
