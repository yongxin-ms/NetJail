// Windows 防火墙的公开 COM 接口（INetFwPolicy2）。
#include "core.h"

#include <netfw.h>
#include <oleauto.h>

namespace fo {
namespace {

template <class T>
class Com {
public:
    Com() = default;
    ~Com() { if (p_) p_->Release(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    T* operator->() const { return p_; }
    T* get() const { return p_; }
    T** put() { return &p_; }
private:
    T* p_ = nullptr;
};

class Bstr {
public:
    Bstr() = default;
    explicit Bstr(const std::wstring& s) : b_(SysAllocStringLen(s.data(), static_cast<UINT>(s.size()))) {}
    ~Bstr() { SysFreeString(b_); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    BSTR get() const { return b_; }
    BSTR* put() { return &b_; }
    std::wstring str() const { return b_ ? std::wstring(b_, SysStringLen(b_)) : std::wstring(); }
private:
    BSTR b_ = nullptr;
};

class WindowsFirewall : public Firewall {
public:
    HRESULT open() {
        HRESULT hr = CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER,
                                      __uuidof(INetFwPolicy2), reinterpret_cast<void**>(policy_.put()));
        return FAILED(hr) ? hr : policy_->get_Rules(rules_.put());
    }

    HRESULT list(std::vector<Rule>& out) override {
        out.clear();
        Com<IUnknown> unk;
        HRESULT hr = rules_->get__NewEnum(unk.put());
        if (FAILED(hr)) return hr;
        Com<IEnumVARIANT> en;
        hr = unk->QueryInterface(IID_IEnumVARIANT, reinterpret_cast<void**>(en.put()));
        if (FAILED(hr)) return hr;
        for (;;) {
            VARIANT v;
            VariantInit(&v);
            ULONG got = 0;
            hr = en->Next(1, &v, &got);
            if (FAILED(hr)) return hr;
            if (hr != S_OK || got == 0) return S_OK;
            Com<INetFwRule> rule;
            if (v.vt == VT_DISPATCH && v.pdispVal)
                v.pdispVal->QueryInterface(__uuidof(INetFwRule), reinterpret_cast<void**>(rule.put()));
            VariantClear(&v);
            if (!rule.get()) continue;
            Bstr group;
            if (FAILED(rule->get_Grouping(group.put())) || group.str() != kGroup) continue;

            Bstr name, desc, app;
            NET_FW_RULE_DIRECTION dir = NET_FW_RULE_DIR_OUT;
            NET_FW_ACTION action = NET_FW_ACTION_ALLOW;
            VARIANT_BOOL enabled = VARIANT_FALSE;
            LONG profiles = 0;
            if (FAILED(hr = rule->get_Name(name.put()))) return hr;
            if (FAILED(hr = rule->get_Description(desc.put()))) return hr;
            if (FAILED(hr = rule->get_ApplicationName(app.put()))) return hr;
            if (FAILED(hr = rule->get_Direction(&dir))) return hr;
            if (FAILED(hr = rule->get_Action(&action))) return hr;
            if (FAILED(hr = rule->get_Enabled(&enabled))) return hr;
            if (FAILED(hr = rule->get_Profiles(&profiles))) return hr;
            constexpr LONG all = NET_FW_PROFILE2_DOMAIN | NET_FW_PROFILE2_PRIVATE | NET_FW_PROFILE2_PUBLIC;
            Rule r;
            r.name = name.str();
            r.folder = desc.str();
            r.program = app.str();
            r.inbound = dir == NET_FW_RULE_DIR_IN;
            r.effective = enabled != VARIANT_FALSE && action == NET_FW_ACTION_BLOCK && (profiles & all) == all;
            out.push_back(std::move(r));
        }
    }

    HRESULT addBlock(const std::wstring& folder, const std::wstring& program, bool inbound) override {
        Com<INetFwRule> rule;
        HRESULT hr = CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwRule),
                                      reinterpret_cast<void**>(rule.put()));
        if (FAILED(hr)) return hr;
        Bstr name(ruleName(folder, program, inbound)), desc(folder), app(program), group(kGroup);
        if (FAILED(hr = rule->put_Name(name.get()))) return hr;
        if (FAILED(hr = rule->put_Description(desc.get()))) return hr;
        if (FAILED(hr = rule->put_ApplicationName(app.get()))) return hr;
        if (FAILED(hr = rule->put_Grouping(group.get()))) return hr;
        if (FAILED(hr = rule->put_Direction(inbound ? NET_FW_RULE_DIR_IN : NET_FW_RULE_DIR_OUT))) return hr;
        if (FAILED(hr = rule->put_Action(NET_FW_ACTION_BLOCK))) return hr;
        if (FAILED(hr = rule->put_Profiles(NET_FW_PROFILE2_ALL))) return hr;
        if (FAILED(hr = rule->put_Enabled(VARIANT_TRUE))) return hr;
        return rules_->Add(rule.get());
    }

    HRESULT remove(const std::wstring& ruleNameToRemove) override {
        return rules_->Remove(Bstr(ruleNameToRemove).get());
    }

    std::wstring warning() override {
        LONG active = 0;
        if (SUCCEEDED(policy_->get_CurrentProfileTypes(&active)))
            for (NET_FW_PROFILE_TYPE2 p : {NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_PUBLIC}) {
                VARIANT_BOOL on = VARIANT_TRUE;
                if ((active & p) && SUCCEEDED(policy_->get_FirewallEnabled(p, &on)) && on == VARIANT_FALSE)
                    return L"Windows 防火墙没有开启，断网不会生效。";
            }
        NET_FW_MODIFY_STATE m = NET_FW_MODIFY_STATE_OK;
        if (SUCCEEDED(policy_->get_LocalPolicyModifyState(&m)) && m == NET_FW_MODIFY_STATE_GP_OVERRIDE)
            return L"这台电脑的防火墙由组织策略管理，断网可能不会生效。";
        return L"";
    }

private:
    Com<INetFwPolicy2> policy_;
    Com<INetFwRules> rules_;
};

}  // namespace

std::unique_ptr<Firewall> openWindowsFirewall(HRESULT& hr) {
    auto fw = std::make_unique<WindowsFirewall>();
    hr = fw->open();
    if (FAILED(hr)) return nullptr;
    return fw;
}

}  // namespace fo
