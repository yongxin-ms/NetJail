// 核心逻辑：扫描程序、检查目录、对照防火墙规则。不含界面代码。
#pragma once
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fo {

constexpr wchar_t kGroup[] = L"FolderOffline";  // 所有规则都在这个分组里

struct Rule {
    std::wstring name;
    std::wstring folder;   // 规则属于列表里的哪个目录（存在规则的“描述”里）
    std::wstring program;
    bool inbound = false;
    bool effective = false;  // 已启用、动作为阻止、对所有网络类型生效
};

class Firewall {
public:
    virtual ~Firewall() = default;
    virtual HRESULT list(std::vector<Rule>& out) = 0;  // 只返回 kGroup 分组
    virtual HRESULT addBlock(const std::wstring& folder, const std::wstring& program, bool inbound) = 0;
    virtual HRESULT remove(const std::wstring& ruleName) = 0;
    virtual std::wstring warning() = 0;  // 防火墙没开等情况；正常时为空
};
std::unique_ptr<Firewall> openWindowsFirewall(HRESULT& hr);

struct ScanResult {
    bool exists = false;
    bool incomplete = false;  // 有子目录读不了
    std::vector<std::wstring> programs;
};

enum class State { Online, Offline, Partial, NoPrograms, Missing };

struct FolderStatus {
    std::wstring folder;
    State state = State::Online;
    size_t programs = 0;
    size_t unblocked = 0;
    size_t rules = 0;
    bool incomplete = false;
};

struct ApplyResult {
    size_t failed = 0;
    HRESULT firstError = S_OK;
    bool incomplete = false;
};
using Progress = std::function<void(size_t done, size_t total)>;

bool samePath(const std::wstring& a, const std::wstring& b);
bool isInside(const std::wstring& child, const std::wstring& parent);  // 相同也算
std::wstring ruleName(const std::wstring& folder, const std::wstring& program, bool inbound);

// 解析成真实的本地路径（防火墙按真实路径匹配），并检查能否加入列表。
// 返回空串表示可以，否则是给用户看的原因。
std::wstring checkFolder(const std::wstring& input, const std::vector<std::wstring>& existing,
                         std::wstring& resolved);

ScanResult scanPrograms(const std::wstring& folder);
FolderStatus evaluate(const std::wstring& folder, const std::vector<Rule>& rules);
ApplyResult block(Firewall& fw, const std::wstring& folder, const Progress& progress = {});
ApplyResult unblock(Firewall& fw, const std::wstring& folder, const Progress& progress = {});
ApplyResult removeAllRules(Firewall& fw);

std::vector<std::wstring> loadFolders();
bool saveFolders(const std::vector<std::wstring>& folders);
void deleteSettings();

}  // namespace fo
