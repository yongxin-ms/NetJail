// 界面文字：中文系统显示中文，其他语言显示英文。
#pragma once
#include <windows.h>
#include <string>

namespace nj {

inline bool useChinese() {
	static const bool zh = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
	return zh;
}

inline const wchar_t* tr(const wchar_t* zh, const wchar_t* en) {
	return useChinese() ? zh : en;
}

// 英文要分单复数，例如 countText(3, L" 个程序", L" program", L" programs")
inline std::wstring countText(size_t n, const wchar_t* zh, const wchar_t* one, const wchar_t* many) {
	return std::to_wstring(n) + tr(zh, n == 1 ? one : many);
}

} // namespace nj
