//=============================================================================//
//
// Purpose: Tests of the movement VM's program identity, authority message
//          codec, pending snapshot queue, program mismatch fallback, session
//          error isolation, command window recovery and warning rate limiting.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "game_tests.h"
#include "game/shared/movement/movement_fingerprint.h"
#include "game/shared/movement/movement_message.h"
#include "game/shared/movement/movement_recovery.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace
{
bool Fingerprint(const char* const pszName, const char* const pszSource, const unsigned nSlots, char (&szOut)[MOVEMENT_FINGERPRINT_LENGTH + 1])
{
	return Movement_FingerprintSource(pszName, pszSource, nSlots, szOut);
}

void FingerprintTests()
{
	char a[MOVEMENT_FINGERPRINT_LENGTH + 1], b[MOVEMENT_FINGERPRINT_LENGTH + 1], c[MOVEMENT_FINGERPRINT_LENGTH + 1];

	Check(Fingerprint("pilot", "x = 1;\nreturn x;\n", 4, a), "fingerprint computes");
	Check(strlen(a) == MOVEMENT_FINGERPRINT_LENGTH, "fingerprint is 64 hex characters");
	Check(Fingerprint("pilot", "x = 1;\r\nreturn x;\r\n", 4, b) && strcmp(a, b) == 0, "CRLF source has the fingerprint of the LF source");
	Check(Fingerprint("pilot", "x = 1;\rreturn x;\r", 4, b) && strcmp(a, b) == 0, "lone CR source has the fingerprint of the LF source");
	Check(Fingerprint("pilot", "x = 1;\r\nreturn x;\r", 4, b) && strcmp(a, b) == 0, "mixed line endings have the fingerprint of the LF source");
	Check(Fingerprint("pilot.slide_grapple", "{\n    local a = 1;\n    local b = \"x\";\n}\n", 64, b)
		&& strcmp(b, "17f036662fdb43a9c55e09558901233cbd8bcb6b2de7cd1b35129cc2da4bbebf") == 0,
		"LF source keeps exact reference SHA-256 fingerprint");
	Check(Fingerprint("pilot.slide_grapple", "{\r\n    local a = 1;\r\n    local b = \"x\";\r\n}\r\n", 64, c)
		&& strcmp(b, c) == 0,
		"CRLF reference source matches LF reference SHA-256 fingerprint");
	Check(!Fingerprint(nullptr, "x = 1;\n", 4, c), "null name rejected by fingerprint");
	Check(!Fingerprint("pilot", nullptr, 4, c), "null source rejected by fingerprint");
	Check(Fingerprint("pilot2", "x = 1;\nreturn x;\n", 4, c) && strcmp(a, c) != 0, "the name is part of the fingerprint");
	Check(Fingerprint("pilot", "x = 1;\nreturn x;\n", 5, c) && strcmp(a, c) != 0, "the slot count is part of the fingerprint");
	Check(Fingerprint("pilot", "x = 2;\nreturn x;\n", 4, c) && strcmp(a, c) != 0, "the source is part of the fingerprint");
	Check(Fingerprint("pilot", "x = 1; \nreturn x;\n", 4, c) && strcmp(a, c) != 0, "trailing blanks are significant");
	Check(Fingerprint("pilot", "x = 1;\nreturn x;\n\n", 4, c) && strcmp(a, c) != 0, "extra blank line is significant");
}

MovementProgram_t MakeProgram(const char* const pszName, const char* const pszSource, const unsigned nSlots)
{
	MovementProgram_t program = {};
	strcpy_s(program.name, pszName);
	program.slots = nSlots;
	Fingerprint(program.name, pszSource, nSlots, program.fingerprint);
	program.registered = true;
	return program;
}

void MessageTests()
{
	const MovementProgram_t program = MakeProgram("pilot.slide_grapple", "program text\n", 3);
	MovementState_t state = {};
	state[0] = 0xDEADBEEF;
	state[1] = 0x00000001;
	state[2] = 0x3F800000;
	state[MOVEMENT_NATIVE_STATE_FIRST] = 0x12345678;

	const MovementJumpState_t jump = { 2, 123.5f };
	char szCommand[MOVEMENT_AUTHORITY_BYTES];
	const size_t nLength = MovementMessage_Format(szCommand, &program, state, jump, 7, 0x00030005, 1234, 99, 17.25f);

	Check(nLength != 0 && nLength == strlen(szCommand), "enabled message formats");

	MovementAuthorityMessage_t parsed;
	Check(MovementMessage_Parse(szCommand, parsed) && parsed.valid, "enabled message parses");
	Check(parsed.enabled && parsed.slots == 3, "enabled message keeps the enabled flag and the slot count");
	Check(strcmp(parsed.name, program.name) == 0 && strcmp(parsed.fingerprint, program.fingerprint) == 0, "enabled message keeps the program identity");
	Check(parsed.generation == 7 && parsed.handle == 0x00030005 && parsed.command == 1234 && parsed.frame == 99, "enabled message keeps the ids");
	Check(parsed.time == 17.25f && parsed.jump == jump, "enabled message keeps the time and the jump state");
	Check(parsed.state[0] == 0xDEADBEEF && parsed.state[1] == 1 && parsed.state[2] == 0x3F800000 && parsed.state[MOVEMENT_NATIVE_STATE_FIRST] == 0x12345678,
		"enabled message keeps the state words");

	// Reusing 'parsed' for a shorter program name must NUL-terminate and clear leftover slots.
	const MovementProgram_t shortProgram = MakeProgram("hop", "short\n", 1);
	MovementState_t shortState = {};
	shortState[0] = 0x00000042;
	char szShort[MOVEMENT_AUTHORITY_BYTES];
	const size_t nShort = MovementMessage_Format(szShort, &shortProgram, shortState, jump, 8, 0x00030005, 1235, 100, 18.0f);
	Check(nShort != 0 && MovementMessage_Parse(szShort, parsed) && parsed.valid, "shorter program message parses into reused struct");
	Check(strcmp(parsed.name, "hop") == 0, "reused struct NUL-terminates shorter program name");
	Check(parsed.state[0] == 0x42 && parsed.state[1] == 0 && parsed.state[2] == 0, "reused struct zeroes unused state slots");

	// Failed parse into a previously valid struct must reset valid to false.
	Check(!MovementMessage_Parse("not a valid movement message", parsed) && !parsed.valid, "failed parse clears valid flag on reused struct");

	// A message with a character in the program name outside the allowed set is rejected.
	std::string bad = szCommand;
	const size_t nName = bad.find("pilot.");
	Check(nName != std::string::npos, "test message names the program");

	if (nName != std::string::npos)
	{
		bad[nName] = '*';
		Check(!MovementMessage_Parse(bad.c_str(), parsed), "a program name with a forbidden character is rejected");
	}

	// Messages cut or extended inside a state word are rejected (the slot count against the program is checked by the VM).
	Check(!MovementMessage_Parse(std::string(szCommand, nLength - 4).c_str(), parsed), "a message cut inside a state word is rejected");
	Check(MovementMessage_Parse(std::string(szCommand, nLength - 8).c_str(), parsed) && parsed.slots == 2, "a message with one slot word fewer reports one slot fewer");
	Check(!MovementMessage_Parse((std::string(szCommand) + "00").c_str(), parsed), "a message with half a state word more is rejected");
	Check(!MovementMessage_Parse("", parsed), "an empty message is rejected");
	Check(!MovementMessage_Parse(nullptr, parsed), "a null message is rejected");

	// Format refuses non-finite floats and out-of-range slot counts.
	const MovementJumpState_t nanJump = { 1, std::numeric_limits<float>::quiet_NaN() };
	Check(MovementMessage_Format(szCommand, &program, state, nanJump, 7, 0x00030005, 1234, 99, 17.25f) == 0, "format rejects NaN jump power");
	Check(MovementMessage_Format(szCommand, &program, state, jump, 7, 0x00030005, 1234, 99, std::numeric_limits<float>::infinity()) == 0, "format rejects infinite time");
	MovementProgram_t badSlots = program;
	badSlots.slots = MOVEMENT_SLOTS + 1;
	Check(MovementMessage_Format(szCommand, &badSlots, state, jump, 7, 0x00030005, 1234, 99, 17.25f) == 0, "format rejects out-of-range slot count");

	char szDisabled[MOVEMENT_AUTHORITY_BYTES];
	const size_t nDisabled = MovementMessage_Format(szDisabled, nullptr, MovementState_t{}, jump, 7, 0x00030005, 1234, 99, 17.25f);
	Check(nDisabled != 0 && MovementMessage_Parse(szDisabled, parsed) && parsed.valid && !parsed.enabled, "disabled message round trips");
	Check(!MovementMessage_Parse((std::string(szDisabled) + " extra").c_str(), parsed), "a disabled message with extra words is rejected");
}

void PendingQueueRecoveryTests()
{
	MovementPendingAuthorityQueue_t queue;
	const MovementProgram_t program = MakeProgram("pilot.slide_grapple", "x = 1;\n", 2);
	const MovementJumpState_t jump = { 1, 10.0f };
	MovementState_t state = {};

	auto formatFrame = [&](const uint32 nFrame, char (&szOut)[MOVEMENT_AUTHORITY_BYTES])
	{
		return MovementMessage_Format(szOut, &program, state, jump, 1, 0x00010002, nFrame, nFrame, static_cast<float>(nFrame));
	};

	// Malformed commands are dropped and counted without poisoning valid commands around them.
	char szCmd[MOVEMENT_AUTHORITY_BYTES];
	Check(formatFrame(10, szCmd) != 0 && queue.PushCommand(szCmd), "valid command enqueues");
	Check(!queue.PushCommand("_delta_movement_native2 corrupt payload"), "malformed command rejected without crash");
	Check(formatFrame(11, szCmd) != 0 && queue.PushCommand(szCmd), "subsequent valid command still enqueues");

	std::vector<uint32> frames;
	uint32 nMalformed = 0, nDropped = 0;
	const size_t nDrained = queue.Drain([&](const MovementAuthorityMessage_t& msg) { frames.push_back(msg.frame); }, nMalformed, nDropped);
	Check(nDrained == 2 && frames.size() == 2 && frames[0] == 10 && frames[1] == 11, "malformed command does not drop valid snapshots");
	Check(nMalformed == 1 && nDropped == 0, "malformed command count is reported");

	// Overflowing the ring buffer (> MOVEMENT_COMMAND_STORAGE) evicts oldest and keeps newest FIFO.
	const uint32 nTotal = MOVEMENT_COMMAND_STORAGE + 25;

	for (uint32 i = 0; i < nTotal; ++i)
	{
		formatFrame(1000 + i, szCmd);
		Check(queue.PushCommand(szCmd), "ring buffer accepts command during stall");
	}

	frames.clear();
	const size_t nOverflowDrained = queue.Drain([&](const MovementAuthorityMessage_t& msg) { frames.push_back(msg.frame); }, nMalformed, nDropped);
	Check(nOverflowDrained == MOVEMENT_COMMAND_STORAGE, "overflow drain returns full capacity");
	Check(nMalformed == 0 && nDropped == 25, "overflow reports exact dropped count without marking malformed");
	Check(!frames.empty() && frames.front() == 1025 && frames.back() == 1000 + nTotal - 1, "overflow keeps newest snapshots in FIFO order");
}

void ProgramMismatchAndReenableTests()
{
	const MovementProgram_t serverLf = MakeProgram("pilot.slide_grapple", "local x = 1;\n", 4);
	const MovementProgram_t clientCrlf = MakeProgram("pilot.slide_grapple", "local x = 1;\r\n", 4);
	const MovementProgram_t clientDiffSource = MakeProgram("pilot.slide_grapple", "local x = 2;\n", 4);
	const MovementProgram_t clientDiffSlots = MakeProgram("pilot.slide_grapple", "local x = 1;\n", 8);

	MovementAuthorityMessage_t msg;
	msg.enabled = true;
	msg.valid = true;
	msg.generation = 1;
	msg.slots = serverLf.slots;
	strcpy_s(msg.name, serverLf.name);
	strcpy_s(msg.fingerprint, serverLf.fingerprint);

	uint32 nMismatchReported = 0;
	bool bWarn = false;

	// CRLF client matches LF server cleanly.
	Check(MovementResolveClientProgram(msg, &clientCrlf, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::ACTIVE && !bWarn,
		"CRLF client program matches LF server program");

	// Missing local program falls back to native prediction and warns once per generation.
	Check(MovementResolveClientProgram(msg, nullptr, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::MISMATCH_FALLBACK && bWarn,
		"missing client program falls back and warns once");
	Check(MovementResolveClientProgram(msg, nullptr, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::MISMATCH_FALLBACK && !bWarn,
		"repeated mismatch in same generation suppresses duplicate warning");

	// Different source / slot count on a new generation warns once again and falls back.
	msg.generation = 2;
	Check(MovementResolveClientProgram(msg, &clientDiffSource, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::MISMATCH_FALLBACK && bWarn,
		"source mismatch falls back on new generation with warning");
	msg.generation = 3;
	Check(MovementResolveClientProgram(msg, &clientDiffSlots, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::MISMATCH_FALLBACK && bWarn,
		"slot count mismatch falls back on new generation with warning");

	// Session error isolation: generation 3 failed -> native fallback without mismatch warning.
	Check(MovementResolveClientProgram(msg, &clientCrlf, 3, nMismatchReported, bWarn) == MovementProgramResolution_t::DISABLED_FOR_SESSION && !bWarn,
		"failed session stays on native fallback without mismatch warning");

	// Clean re-enable: server starts generation 4 -> client resumes active prediction.
	msg.generation = 4;
	Check(MovementResolveClientProgram(msg, &clientCrlf, 3, nMismatchReported, bWarn) == MovementProgramResolution_t::ACTIVE && !bWarn,
		"new session generation cleanly re-enables client prediction after previous session error");

	// Server disabled -> DISABLED cleanly.
	msg.enabled = false;
	Check(MovementResolveClientProgram(msg, &clientCrlf, 0, nMismatchReported, bWarn) == MovementProgramResolution_t::DISABLED && !bWarn,
		"disabled authority message disables client prediction cleanly");
}

void PredecessorAndAckRecoveryTests()
{
	std::array<MovementCommandState_t, MOVEMENT_COMMAND_STORAGE> predictions = {};
	MovementState_t baselineState = {};
	baselineState[0] = 111;
	const MovementJumpState_t baselineJump = { 1, 50.0f };

	const MovementState_t* pState = nullptr;
	const MovementJumpState_t* pJump = nullptr;

	// Invalid baseline -> native fallback.
	Check(!MovementSelectPredecessor(101, false, 100, baselineState, baselineJump, predictions, pState, pJump),
		"invalid baseline falls back to native");

	// Command <= baseline or outside prediction window -> native fallback.
	Check(!MovementSelectPredecessor(100, true, 100, baselineState, baselineJump, predictions, pState, pJump),
		"command equal to baseline falls back to native");
	Check(!MovementSelectPredecessor(99, true, 100, baselineState, baselineJump, predictions, pState, pJump),
		"command before baseline falls back to native");
	Check(!MovementSelectPredecessor(100 + MOVEMENT_COMMAND_WINDOW + 1, true, 100, baselineState, baselineJump, predictions, pState, pJump),
		"command outside prediction window falls back to native");

	// Command baseline + 1 uses baseline state and jump.
	Check(MovementSelectPredecessor(101, true, 100, baselineState, baselineJump, predictions, pState, pJump)
		&& pState == &baselineState && pJump == &baselineJump,
		"first command after baseline selects baseline state");

	// Missing predecessor -> native fallback.
	Check(!MovementSelectPredecessor(102, true, 100, baselineState, baselineJump, predictions, pState, pJump),
		"missing predecessor snapshot falls back to native");

	// Populate predecessor 101 -> command 102 selects it.
	MovementCommandState_t& slot101 = predictions[101 % MOVEMENT_COMMAND_STORAGE];
	slot101.command = 101;
	slot101.valid = true;
	slot101.state[0] = 222;
	slot101.jump = { 0, 25.0f };
	Check(MovementSelectPredecessor(102, true, 100, baselineState, baselineJump, predictions, pState, pJump)
		&& pState == &slot101.state && pJump == &slot101.jump,
		"available predecessor snapshot is selected");

	// Backwards ack detection handles monotonic, backwards, and uint32 wrap-around.
	Check(!MovementCheckBackwardsAck(false, 500, 10), "uninitialized ack is not treated as backwards");
	Check(!MovementCheckBackwardsAck(true, 500, 500), "same ack is not backwards");
	Check(!MovementCheckBackwardsAck(true, 500, 501), "forward ack is not backwards");
	Check(MovementCheckBackwardsAck(true, 500, 499), "lower ack is detected as backwards for clean reset");
	Check(!MovementCheckBackwardsAck(true, 0xFFFFFFFEu, 2u), "uint32 wrap-around is forward, not backwards");
}

void RateLimiterTests()
{
	MovementRateLimiter_t limiter;
	uint32 nSuppressed = 99;

	Check(limiter.ShouldWarn(1000, 5000, nSuppressed) && nSuppressed == 0, "first warning fires immediately");
	Check(!limiter.ShouldWarn(1500, 5000, nSuppressed) && nSuppressed == 0, "warning inside interval is suppressed");
	Check(!limiter.ShouldWarn(5999, 5000, nSuppressed) && nSuppressed == 0, "warning just before interval boundary is suppressed");
	Check(limiter.ShouldWarn(6000, 5000, nSuppressed) && nSuppressed == 2, "warning after interval fires with suppressed count");
	Check(!limiter.ShouldWarn(6001, 5000, nSuppressed), "counter resets after firing");
	limiter.Reset();
	Check(limiter.ShouldWarn(6002, 5000, nSuppressed) && nSuppressed == 0, "reset allows immediate warning");
}

void StaleVmOwnershipTests()
{
	// Regression test for UAF in OwningVm when CLIENT VM is destroyed (e.g. disconnect from
	// dedicated server) and a new SERVER VM calls Movement_Register before a new CLIENT VM exists.
	const uintp nFreedClientAddr = 0xDEAD000000001234ull;
	const void* const pStaleClientOwner = reinterpret_cast<const void*>(nFreedClientAddr);
	int nServerOwner = 1;
	int nServerShared = 2;
	int nClientOwnerNew = 3;
	int nClientSharedNew = 4;
	int nUiShared = 5;

	std::array<const void*, MOVEMENT_DOMAIN_COUNT> cachedOwners = { pStaleClientOwner, &nServerOwner };
	bool bDereferencedStale = false;

	const auto resolveWithLive = [&](const void* const pQueryShared, const void* const pLiveClient, const void* const pLiveServer)
	{
		return MovementResolveOwningDomain(
			pQueryShared,
			cachedOwners,
			[&](const MovementDomain_t domain) -> const void*
			{
				return domain == MovementDomain_t::CLIENT ? pLiveClient : pLiveServer;
			},
			[&](const void* const pLiveOwner) -> const void*
			{
				if (pLiveOwner == pStaleClientOwner)
				{
					bDereferencedStale = true;
					return nullptr;
				}

				if (pLiveOwner == &nServerOwner)
					return &nServerShared;

				if (pLiveOwner == &nClientOwnerNew)
					return &nClientSharedNew;

				return nullptr;
			});
	};

	// CLIENT VM was destroyed (live CLIENT is nullptr), SERVER VM is live and registers a program:
	// must resolve to AUTHORITY without ever dereferencing the stale CLIENT pointer!
	const int nServerDomain = resolveWithLive(&nServerShared, nullptr, &nServerOwner);
	Check(nServerDomain == static_cast<int>(MovementDomain_t::AUTHORITY),
		"live SERVER VM resolves to AUTHORITY even if cached CLIENT owner is stale");
	Check(!bDereferencedStale, "stale freed CLIENT VM owner is never dereferenced");

	// Replaced CLIENT VM (live CLIENT != cached CLIENT): must not dereference stale cached pointer.
	const int nStillServer = resolveWithLive(&nServerShared, &nClientOwnerNew, &nServerOwner);
	Check(nStillServer == static_cast<int>(MovementDomain_t::AUTHORITY) && !bDereferencedStale,
		"replaced CLIENT VM does not dereference stale cached CLIENT owner");

	// Foreign/UI VM shared state must return -1 without touching stale pointers.
	const int nForeign = resolveWithLive(&nUiShared, nullptr, &nServerOwner);
	Check(nForeign == -1 && !bDereferencedStale, "UI/foreign VM does not match any movement domain");

	// After CLIENT VM registers its new owner, both domains resolve accurately.
	cachedOwners[static_cast<size_t>(MovementDomain_t::CLIENT)] = &nClientOwnerNew;
	Check(resolveWithLive(&nClientSharedNew, &nClientOwnerNew, &nServerOwner) == static_cast<int>(MovementDomain_t::CLIENT),
		"newly registered CLIENT VM resolves to CLIENT domain");
	Check(resolveWithLive(nullptr, &nClientOwnerNew, &nServerOwner) == -1,
		"null shared state returns -1");
}
}

int Movement_RunTests()
{
	FingerprintTests();
	MessageTests();
	PendingQueueRecoveryTests();
	ProgramMismatchAndReenableTests();
	PredecessorAndAckRecoveryTests();
	RateLimiterTests();
	StaleVmOwnershipTests();
	return 0;
}
