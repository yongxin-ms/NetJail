#pragma once
#include "../src/core.h"
#include <algorithm>
// 内存里的假防火墙：只用于测试，不碰系统设置。
struct FakeFirewall : fo::Firewall {
    std::vector<fo::Rule> rules;
    std::wstring failFor;
    HRESULT list(std::vector<fo::Rule>& out) override { out = rules; return S_OK; }
    HRESULT addBlock(const std::wstring& f, const std::wstring& p, bool in) override {
        if (!failFor.empty() && p.find(failFor) != std::wstring::npos) return E_ACCESSDENIED;
        rules.push_back({fo::ruleName(f, p, in), f, p, in, true});
        return S_OK;
    }
    HRESULT remove(const std::wstring& n) override {
        rules.erase(std::remove_if(rules.begin(), rules.end(), [&](auto& r) { return r.name == n; }), rules.end());
        return S_OK;
    }
    std::wstring warning() override { return L""; }
};
