#pragma once

// Shared receiver layouts for a real DLL export -> member detour -> trampoline.
struct FixtureMemberReceiver
{
	int value;
	int calls;
	int Transform(int input);
	double Scale(double input, float weight) const;
	int Variadic(const char* label, ...);
};

struct FixtureLeftReceiver
{
	int left;
};
struct FixtureRightReceiver
{
	int right;
	int Adjusted(int input) { return right + input; }
};
struct FixtureMultipleReceiver : FixtureLeftReceiver, FixtureRightReceiver
{
	int value;
	int Transform(int input);
};
