//=============================================================================//
//
// Purpose: Compile hook address literals without runtime parsing or allocation.
//
//=============================================================================//
#pragma once

#include <array>
#include "tier0/platform.h"
#include <limits>
#include <string_view>

namespace HookSys
{
enum class TargetKind { Module, Offset, Signature, Export };
struct Target
{
	const char* module;
	TargetKind kind;
	uintp rva;
	const uint8* pattern;
	const char* mask;
	size_t length;
	const char* exportName = nullptr;
};

namespace AddressDetail
{
constexpr bool IsSpace(char ch)
{
	return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}
constexpr std::string_view Trim(std::string_view text)
{
	while (!text.empty() && IsSpace(text.front())) text.remove_prefix(1);
	while (!text.empty() && IsSpace(text.back())) text.remove_suffix(1);
	return text;
}
constexpr int Hex(char ch)
{
	if (ch >= '0' && ch <= '9') return ch - '0';
	if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
	return -1;
}
constexpr char Lower(char ch)
{
	return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}
constexpr bool IsModule(std::string_view text)
{
	if (text.size() <= 4) return false;
	for (char ch : text)
		if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
			(ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.')) return false;
	const auto suffix = text.substr(text.size() - 4);
	return suffix[0] == '.' &&
		((Lower(suffix[1]) == 'd' && Lower(suffix[2]) == 'l' && Lower(suffix[3]) == 'l') ||
		 (Lower(suffix[1]) == 'e' && Lower(suffix[2]) == 'x' && Lower(suffix[3]) == 'e'));
}
struct PatternInfo
{
	size_t length = 0;
	bool concrete = false;
	bool valid = true;
};
constexpr PatternInfo Pattern(std::string_view text)
{
	PatternInfo result;
	while (!(text = Trim(text)).empty())
	{
		size_t end = 0;
		while (end < text.size() && !IsSpace(text[end])) ++end;
		const auto token = text.substr(0, end);
		if (token == "?" || token == "??") {}
		else if (token.size() == 2 && Hex(token[0]) >= 0 && Hex(token[1]) >= 0)
			result.concrete = true;
		else
			return { 0, false, false };
		++result.length;
		text.remove_prefix(end);
	}
	return result;
}
struct Layout
{
	std::string_view module;
	std::string_view pattern;
	TargetKind kind = TargetKind::Signature;
	uintp rva = 0;
	bool valid = false;
	std::string_view exportName;
};
constexpr Layout Parse(std::string_view text)
{
	Layout result;
	text = Trim(text);
	const size_t bang = text.find('!');
	if (bang != std::string_view::npos)
	{
		const auto module = Trim(text.substr(0, bang));
		const auto name = Trim(text.substr(bang + 1));
		const bool valid = IsModule(module) && !name.empty() &&
			name.find_first_of(" \t\r\n+!") == std::string_view::npos;
		return { module, {}, TargetKind::Export, 0, valid, name };
	}
	const size_t plus = text.find('+');
	if (plus == std::string_view::npos)
	{
		if (IsModule(text)) return { text, {}, TargetKind::Module, 0, true };
		result.pattern = text;
	}
	else
	{
		result.module = Trim(text.substr(0, plus));
		if (!IsModule(result.module)) return result;
		text = Trim(text.substr(plus + 1));
		if (text.size() >= 2 && text[0] == '0' && Lower(text[1]) == 'x')
		{
			result.kind = TargetKind::Offset;
			const size_t colon = text.find(':');
			const auto offset = Trim(text.substr(0, colon));
			if (offset.size() <= 2) return result;
			for (size_t i = 2; i < offset.size(); ++i)
			{
				const int digit = Hex(offset[i]);
				if (digit < 0 || result.rva > ((std::numeric_limits<uintp>::max)() - digit) / 16) return result;
				result.rva = result.rva * 16 + digit;
			}
			if (colon != std::string_view::npos)
			{
				result.pattern = Trim(text.substr(colon + 1));
				if (result.pattern.empty()) return result;
			}
		}
		else result.pattern = text;
	}
	const auto pattern = Pattern(result.pattern);
	result.valid = pattern.valid && (result.kind == TargetKind::Offset || pattern.concrete);
	return result;
}
}

template<size_t ModuleSize, size_t PatternSize, size_t ExportSize = 1> struct CompiledAddress
{
	std::array<char, ModuleSize> module{};
	std::array<uint8, PatternSize> bytes{};
	std::array<char, PatternSize> mask{};
	TargetKind kind = TargetKind::Signature;
	std::array<char, ExportSize> exportName{};
	uintp rva = 0;
	bool valid = false;
	constexpr Target View() const
	{
		return { module.data(), kind, rva, bytes.data(), mask.data(), PatternSize, exportName.data() };
	}
};

template<class StringHolder> constexpr auto CompileAddress(StringHolder text)
{
	constexpr auto layout = AddressDetail::Parse(text());
	constexpr auto pattern = AddressDetail::Pattern(layout.pattern);
	CompiledAddress<layout.module.size() + 1, pattern.length, layout.exportName.size() + 1> result;
	result.kind = layout.kind;
	result.rva = layout.rva;
	result.valid = layout.valid;
	if (!layout.valid) return result;
	for (size_t i = 0; i < layout.module.size(); ++i) result.module[i] = layout.module[i];
	for (size_t i = 0; i < layout.exportName.size(); ++i) result.exportName[i] = layout.exportName[i];
	auto remaining = layout.pattern;
	for (size_t i = 0; i < pattern.length; ++i)
	{
		remaining = AddressDetail::Trim(remaining);
		size_t end = 0;
		while (end < remaining.size() && !AddressDetail::IsSpace(remaining[end])) ++end;
		result.mask[i] = remaining[0] == '?' ? '?' : 'x';
		if (result.mask[i] == 'x')
			result.bytes[i] = static_cast<uint8>((AddressDetail::Hex(remaining[0]) << 4) | AddressDetail::Hex(remaining[1]));
		remaining.remove_prefix(end);
	}
	return result;
}
}
