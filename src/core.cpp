#include "core.h"
#include "text.h"

#include <shlobj.h>
#include <algorithm>
#include <cwchar>
#include <set>

namespace nj {
namespace {

constexpr wchar_t kRegKey[] = L"Software\\NetJail";
constexpr wchar_t kRegValue[] = L"Folders";

struct PathLess {
	bool operator()(const std::wstring& a, const std::wstring& b) const {
		return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
	}
};

std::wstring longPath(const std::wstring& p) {
	return L"\\\\?\\" + p;
}

bool isDirectory(const std::wstring& p) {
	DWORD a = GetFileAttributesW(longPath(p).c_str());
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool isProgram(const wchar_t* name) {
	const wchar_t* dot = wcsrchr(name, L'.');
	return dot && (!_wcsicmp(dot, L".exe") || !_wcsicmp(dot, L".com") || !_wcsicmp(dot, L".scr"));
}

std::wstring knownFolder(REFKNOWNFOLDERID id) {
	PWSTR p = nullptr;
	std::wstring s;
	if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p)
		s = p;
	CoTaskMemFree(p);
	return s;
}

std::wstring parentOf(const std::wstring& p) {
	size_t i = p.find_last_of(L'\\');
	return i == std::wstring::npos ? L"" : p.substr(0, i);
}
std::wstring leafOf(const std::wstring& p) {
	size_t i = p.find_last_of(L'\\');
	return i == std::wstring::npos ? p : p.substr(i + 1);
}

std::wstring protectedReason(const std::wstring& p) {
	const std::wstring tooBroad = tr(L"这个文件夹范围太大，会影响很多不相关的程序。请选择具体软件的文件夹。",
		L"This folder is too broad and would affect many unrelated programs. Choose the folder of a specific app.");
	const std::wstring system = tr(L"这是 Windows 自己的文件夹，断网可能影响系统更新和安全防护。",
		L"This folder belongs to Windows. Blocking it could break updates and security.");
	if (p.size() <= 3)
		return tooBroad;

	std::wstring windows = knownFolder(FOLDERID_Windows);
	if (!windows.empty() && isInside(p, windows))
		return system;

	std::wstring programData = knownFolder(FOLDERID_ProgramData);
	if (!programData.empty() && isInside(p, programData + L"\\Microsoft"))
		return system;

	const std::wstring roots[] = {knownFolder(FOLDERID_ProgramFiles), knownFolder(FOLDERID_ProgramFilesX86)};
	for (const auto& r : roots) {
		if (r.empty())
			continue;
		if (samePath(p, r) || samePath(p, r + L"\\Common Files"))
			return tooBroad;
		if (isInside(p, r + L"\\WindowsApps"))
			return tr(
				L"暂不支持微软商店安装的应用。", L"Apps installed from the Microsoft Store are not supported yet.");
		if (isInside(p, r + L"\\Windows Defender") || isInside(p, r + L"\\Windows Defender Advanced Threat Protection"))
			return system;
	}
	if (!programData.empty() && samePath(p, programData))
		return tooBroad;

	std::wstring users = knownFolder(FOLDERID_UserProfiles);
	if (!users.empty()) {
		if (samePath(p, users) || samePath(parentOf(p), users))
			return tooBroad;
		// C:\Users\<name>\AppData 以及它下面的 Local / LocalLow / Roaming
		std::wstring leaf = leafOf(p), up = parentOf(p);
		if (!_wcsicmp(leaf.c_str(), L"AppData") && samePath(parentOf(up), users))
			return tooBroad;
		if (!_wcsicmp(leafOf(up).c_str(), L"AppData") && samePath(parentOf(parentOf(up)), users))
			return tooBroad;
	}
	return L"";
}

} // namespace

bool samePath(const std::wstring& a, const std::wstring& b) {
	return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool isInside(const std::wstring& child, const std::wstring& parent) {
	if (parent.empty() || child.size() < parent.size())
		return false;
	if (!samePath(child.substr(0, parent.size()), parent))
		return false;
	return child.size() == parent.size() || parent.back() == L'\\' || child[parent.size()] == L'\\';
}

std::wstring ruleName(const std::wstring& folder, const std::wstring& program, bool inbound) {
	(void)folder; // 列表里的目录互不包含，所以程序路径加方向就是唯一的
	return std::wstring(L"NetJail ") + (inbound ? L"[In] " : L"[Out] ") + program;
}

std::wstring checkFolder(const std::wstring& input, const std::vector<std::wstring>& existing, std::wstring& resolved) {
	HANDLE h = CreateFileW(input.c_str(),
		0,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS,
		nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return tr(L"打不开这个文件夹。", L"This folder can't be opened.");
	std::wstring buf(32768, L'\0');
	DWORD n = GetFinalPathNameByHandleW(h, &buf[0], static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED);
	CloseHandle(h);
	if (n == 0 || n >= buf.size())
		return tr(L"无法确定这个文件夹的真实路径。", L"The real path of this folder can't be determined.");
	buf.resize(n);
	if (buf.compare(0, 8, L"\\\\?\\UNC\\") == 0)
		return tr(L"暂不支持网络共享里的文件夹。", L"Folders on network shares are not supported yet.");
	if (buf.compare(0, 4, L"\\\\?\\") == 0)
		buf.erase(0, 4);
	if (buf.size() < 3 || buf[1] != L':')
		return tr(L"只支持本机磁盘上的文件夹。", L"Only folders on local disks are supported.");
	while (buf.size() > 3 && buf.back() == L'\\')
		buf.pop_back();
	if (!isDirectory(buf))
		return tr(L"请选择文件夹，而不是文件。", L"Choose a folder, not a file.");
	resolved = buf;

	std::wstring why = protectedReason(buf);
	if (!why.empty())
		return why;
	for (const auto& e : existing) {
		if (samePath(buf, e))
			return tr(L"这个文件夹已经在列表里了。", L"This folder is already in the list.");
		if (isInside(buf, e))
			return tr(L"它已经包含在列表里的这个文件夹中：\n", L"It is already covered by this folder in the list:\n") +
				   e;
		if (isInside(e, buf))
			return tr(L"它里面的这个文件夹已经在列表里，请先移除：\n",
					   L"It contains this folder, which is already in the list. Remove that one first:\n") +
				   e;
	}
	return L"";
}

ScanResult scanPrograms(const std::wstring& folder) {
	ScanResult r;
	r.exists = isDirectory(folder);
	if (!r.exists)
		return r;
	std::vector<std::wstring> stack{folder};
	while (!stack.empty()) {
		std::wstring dir = std::move(stack.back());
		stack.pop_back();
		WIN32_FIND_DATAW fd;
		HANDLE h =
			FindFirstFileExW((longPath(dir) + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
		if (h == INVALID_HANDLE_VALUE) {
			if (GetLastError() != ERROR_FILE_NOT_FOUND)
				r.incomplete = true;
			continue;
		}
		do {
			if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
				continue;
			// 符号链接和目录联接指向别处，跳过，避免循环和误伤目录外的程序
			if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd.dwReserved0))
				continue;
			std::wstring full = dir + L"\\" + fd.cFileName;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				stack.push_back(std::move(full));
			else if (isProgram(fd.cFileName))
				r.programs.push_back(std::move(full));
		} while (FindNextFileW(h, &fd));
		if (GetLastError() != ERROR_NO_MORE_FILES)
			r.incomplete = true;
		FindClose(h);
	}
	std::sort(r.programs.begin(), r.programs.end(), PathLess());
	return r;
}

FolderStatus evaluate(const std::wstring& folder, const std::vector<Rule>& rules) {
	FolderStatus s;
	s.folder = folder;
	ScanResult scan = scanPrograms(folder);
	s.programs = scan.programs.size();
	s.incomplete = scan.incomplete;
	std::set<std::wstring, PathLess> in, out;
	for (const auto& r : rules) {
		if (!samePath(r.folder, folder))
			continue;
		++s.rules;
		if (r.effective)
			(r.inbound ? in : out).insert(r.program);
	}
	for (const auto& p : scan.programs)
		if (!in.count(p) || !out.count(p))
			++s.unblocked;

	if (!scan.exists)
		s.state = State::Missing;
	else if (scan.programs.empty())
		s.state = State::NoPrograms;
	else if (s.rules == 0)
		s.state = State::Online;
	else
		s.state = s.unblocked ? State::Partial : State::Offline;
	return s;
}

ApplyResult block(Firewall& fw, const std::wstring& folder, const Progress& progress) {
	ApplyResult res;
	auto note = [&](HRESULT hr) {
		if (FAILED(hr)) {
			if (!res.failed++)
				res.firstError = hr;
		}
	};
	std::vector<Rule> rules;
	HRESULT hr = fw.list(rules);
	if (FAILED(hr)) {
		note(hr);
		return res;
	}

	ScanResult scan = scanPrograms(folder);
	res.incomplete = scan.incomplete;
	if (!scan.exists) {
		note(HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND));
		return res;
	}

	std::set<std::wstring, PathLess> programs(scan.programs.begin(), scan.programs.end());
	std::set<std::wstring, PathLess> have[2];
	std::vector<std::wstring> stale;
	for (const auto& r : rules) {
		if (!samePath(r.folder, folder))
			continue;
		// 有子目录读不了时，不能断定程序已经不在，保留旧规则
		bool gone = !programs.count(r.program) && !scan.incomplete;
		if (gone || !r.effective)
			stale.push_back(r.name);
		else
			have[r.inbound].insert(r.program);
	}
	size_t total = stale.size(), done = 0;
	for (const auto& p : scan.programs)
		total += !have[0].count(p) + !have[1].count(p);

	// 失效规则可能和新规则同名，所以先删后加
	for (const auto& n : stale) {
		note(fw.remove(n));
		if (progress)
			progress(++done, total);
	}
	for (const auto& p : scan.programs)
		for (int inbound = 0; inbound < 2; ++inbound) {
			if (have[inbound].count(p))
				continue;
			note(fw.addBlock(folder, p, inbound != 0));
			if (progress)
				progress(++done, total);
		}
	return res;
}

ApplyResult unblock(Firewall& fw, const std::wstring& folder, const Progress& progress) {
	ApplyResult res;
	std::vector<Rule> rules;
	HRESULT hr = fw.list(rules);
	if (FAILED(hr)) {
		res.failed = 1;
		res.firstError = hr;
		return res;
	}
	rules.erase(std::remove_if(rules.begin(),
					rules.end(),
					[&](const Rule& r) {
						return !samePath(r.folder, folder);
					}),
		rules.end());
	size_t done = 0;
	for (const auto& r : rules) {
		hr = fw.remove(r.name);
		if (FAILED(hr) && !res.failed++)
			res.firstError = hr;
		if (progress)
			progress(++done, rules.size());
	}
	return res;
}

ApplyResult removeAllRules(Firewall& fw) {
	ApplyResult res;
	std::vector<Rule> rules;
	HRESULT hr = fw.list(rules);
	if (FAILED(hr)) {
		res.failed = 1;
		res.firstError = hr;
		return res;
	}
	for (const auto& r : rules) {
		hr = fw.remove(r.name);
		if (FAILED(hr) && !res.failed++)
			res.firstError = hr;
	}
	return res;
}

std::vector<std::wstring> loadFolders() {
	std::vector<std::wstring> out;
	DWORD bytes = 0;
	if (RegGetValueW(HKEY_LOCAL_MACHINE, kRegKey, kRegValue, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes))
		return out;
	std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, L'\0');
	bytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
	if (RegGetValueW(HKEY_LOCAL_MACHINE, kRegKey, kRegValue, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &bytes))
		return out;
	for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1)
		out.emplace_back(p);
	return out;
}

bool saveFolders(const std::vector<std::wstring>& folders) {
	std::wstring multi;
	for (const auto& f : folders) {
		multi += f;
		multi.push_back(L'\0');
	}
	multi.push_back(L'\0');
	return RegSetKeyValueW(HKEY_LOCAL_MACHINE,
			   kRegKey,
			   kRegValue,
			   REG_MULTI_SZ,
			   multi.data(),
			   static_cast<DWORD>(multi.size() * sizeof(wchar_t))) == ERROR_SUCCESS;
}

void deleteSettings() {
	RegDeleteTreeW(HKEY_LOCAL_MACHINE, kRegKey);
}

} // namespace nj
