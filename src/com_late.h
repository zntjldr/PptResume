// com_late.h — tiny COM late-binding helpers (IDispatch + RAII), no ATL/type library required.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace com {

template <typename T>
class Ref {
public:
    Ref() = default;
    explicit Ref(T* p) : p_(p) {}
    ~Ref() { Reset(); }

    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;

    Ref(Ref&& other) noexcept : p_(other.p_) { other.p_ = nullptr; }
    Ref& operator=(Ref&& other) noexcept {
        if (this != &other) {
            Reset();
            p_ = other.p_;
            other.p_ = nullptr;
        }
        return *this;
    }

    void Reset() {
        if (p_) p_->Release();
        p_ = nullptr;
    }
    T* Get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** Put() {
        Reset();
        return &p_;
    }
    void Attach(T* p) {
        Reset();
        p_ = p;
    }

private:
    T* p_ = nullptr;
};

// Variant wrapper. Construction from raw values is explicit via factory functions.
class Variant {
public:
    Variant() { VariantInit(&v_); }
    ~Variant() { VariantClear(&v_); }

    Variant(const Variant& other) {
        VariantInit(&v_);
        VariantCopy(&v_, const_cast<VARIANT*>(&other.v_));
    }
    Variant& operator=(const Variant& other) {
        if (this != &other) {
            VariantClear(&v_);
            VariantInit(&v_);
            VariantCopy(&v_, const_cast<VARIANT*>(&other.v_));
        }
        return *this;
    }
    Variant(Variant&& other) noexcept {
        v_ = other.v_;
        VariantInit(&other.v_);
    }
    Variant& operator=(Variant&& other) noexcept {
        if (this != &other) {
            VariantClear(&v_);
            v_ = other.v_;
            VariantInit(&other.v_);
        }
        return *this;
    }

    static Variant Int(long n) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = n;
        return Variant::Adopt(v);
    }
    static Variant Bool(bool b) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_BOOL;
        v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
        return Variant::Adopt(v);
    }
    static Variant Str(const std::wstring& s) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocStringLen(s.c_str(), static_cast<UINT>(s.size()));
        return Variant::Adopt(v);
    }
    // Placeholder for an omitted optional argument.
    static Variant Missing() {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_ERROR;
        v.scode = DISP_E_PARAMNOTFOUND;
        return Variant::Adopt(v);
    }
    static Variant FromDispatch(IDispatch* d) {
        VARIANT v;
        VariantInit(&v);
        if (d) {
            v.vt = VT_DISPATCH;
            v.pdispVal = d;
            d->AddRef();
        }
        return Variant::Adopt(v);
    }

    VARIANT* raw() { return &v_; }
    const VARIANT* raw() const { return &v_; }
    VARTYPE vt() const { return v_.vt; }

    bool AsString(std::wstring& out) const {
        if (v_.vt == VT_BSTR && v_.bstrVal) {
            out.assign(v_.bstrVal, SysStringLen(v_.bstrVal));
            return true;
        }
        if (v_.vt == VT_BSTR) {  // null BSTR
            out.clear();
            return true;
        }
        return false;
    }
    std::wstring AsString() const {
        std::wstring s;
        AsString(s);
        return s;
    }
    long AsLong() const {
        switch (v_.vt) {
            case VT_I4: return v_.lVal;
            case VT_I2: return v_.iVal;
            case VT_I1: return v_.cVal;
            case VT_INT: return v_.intVal;
            case VT_UI4: return static_cast<long>(v_.ulVal);
            case VT_UI2: return static_cast<long>(v_.uiVal);
            case VT_UI1: return static_cast<long>(v_.bVal);
            case VT_UINT: return static_cast<long>(v_.uintVal);
            case VT_R4: return static_cast<long>(v_.fltVal);
            case VT_R8: return static_cast<long>(v_.dblVal);
            case VT_BOOL: return v_.boolVal == VARIANT_TRUE ? 1 : 0;
            case VT_CY: return static_cast<long>(v_.cyVal.Lo);
            default: return 0;
        }
    }
    bool IsError() const {
        return v_.vt == VT_ERROR || v_.vt == VT_EMPTY || v_.vt == VT_NULL;
    }
    IDispatch* AsDispatch() const {
        if (v_.vt == VT_DISPATCH && v_.pdispVal) {
            v_.pdispVal->AddRef();
            return v_.pdispVal;
        }
        return nullptr;
    }

private:
    static Variant Adopt(VARIANT v) {
        Variant out;
        VariantClear(&out.v_);
        out.v_ = v;
        return out;
    }

    VARIANT v_;
};

// A late-bound IDispatch reference with named member access.
class Object {
public:
    Object() = default;
    explicit Object(IDispatch* d, bool addRef = true) {
        if (d) {
            if (addRef) d->AddRef();
            d_.Attach(d);
        }
    }
    Object(Object&&) noexcept = default;
    Object& operator=(Object&&) noexcept = default;
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;

    explicit operator bool() const { return static_cast<bool>(d_); }
    IDispatch* dispatch() const { return d_.Get(); }

    bool GetName(const wchar_t* name, DISPID& id) const {
        if (!d_) return false;
        LPOLESTR n = const_cast<LPOLESTR>(name);
        return SUCCEEDED(d_->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id));
    }

    bool Invoke(DISPID id, WORD flags, std::initializer_list<Variant> args, Variant* result) const {
        if (!d_) return false;
        // DISPPARAMS arguments are in reverse order.
        std::vector<VARIANT> rev;
        rev.reserve(args.size());
        for (auto it = args.end(); it != args.begin();) {
            --it;
            rev.push_back(*it->raw());
        }
        DISPPARAMS dp{};
        dp.rgvarg = rev.empty() ? nullptr : rev.data();
        dp.cArgs = static_cast<UINT>(rev.size());

        Variant local;
        if (result) VariantClear(result->raw());
        VARIANT* out = result ? result->raw() : local.raw();

        EXCEPINFO ei{};
        UINT argErr = 0;
        HRESULT hr = d_->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &dp, out, &ei, &argErr);
        if (ei.bstrSource) SysFreeString(ei.bstrSource);
        if (ei.bstrDescription) SysFreeString(ei.bstrDescription);
        if (ei.bstrHelpFile) SysFreeString(ei.bstrHelpFile);
        if (FAILED(hr)) return false;
        if (result && result->vt() == VT_ERROR) return false;
        return true;
    }

    // Property / zero-arg method getter.
    bool Get(const wchar_t* name, Variant& out) const {
        DISPID id;
        if (!GetName(name, id)) return false;
        return Invoke(id, DISPATCH_PROPERTYGET | DISPATCH_METHOD, {}, &out);
    }
    bool Get(const wchar_t* name, Object& out) const {
        Variant v;
        if (!Get(name, v)) return false;
        out = Object(v.AsDispatch(), false);  // AsDispatch already AddRef'ed
        return static_cast<bool>(out);
    }
    bool Get(const wchar_t* name, long& out) const {
        Variant v;
        if (!Get(name, v)) return false;
        out = v.AsLong();
        return true;
    }
    bool Get(const wchar_t* name, std::wstring& out) const {
        Variant v;
        if (!Get(name, v)) return false;
        return v.AsString(out);
    }
    bool GetBool(const wchar_t* name, bool& out) const {
        Variant v;
        if (!Get(name, v)) return false;
        out = v.AsLong() != 0;
        return true;
    }

    // Method / parameterized property call.
    bool Call(const wchar_t* name, std::initializer_list<Variant> args, Variant* result = nullptr) const {
        DISPID id;
        if (!GetName(name, id)) return false;
        return Invoke(id, DISPATCH_METHOD | DISPATCH_PROPERTYGET, args, result);
    }
    bool CallGet(const wchar_t* name, std::initializer_list<Variant> args, Object& out) const {
        Variant v;
        if (!Call(name, args, &v)) return false;
        if (v.vt() != VT_DISPATCH) return false;
        // AsDispatch AddRefs exactly once; Object(..., false) adopts that reference.
        IDispatch* disp = v.AsDispatch();
        if (!disp) return false;
        out = Object(disp, false);
        return static_cast<bool>(out);
    }
    bool CallLong(const wchar_t* name, std::initializer_list<Variant> args, long& out) const {
        Variant v;
        if (!Call(name, args, &v)) return false;
        if (v.vt() == VT_EMPTY || v.vt() == VT_NULL) return false;
        out = v.AsLong();
        return true;
    }
    bool Set(const wchar_t* name, const Variant& value) const {
        DISPID id;
        if (!GetName(name, id)) return false;
        VARIANT v = *value.raw();
        DISPID named = DISPID_PROPERTYPUT;
        DISPPARAMS dp{};
        dp.rgvarg = &v;
        dp.cArgs = 1;
        dp.rgdispidNamedArgs = &named;
        dp.cNamedArgs = 1;
        Variant local;
        EXCEPINFO ei{};
        UINT argErr = 0;
        HRESULT hr = d_->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &dp, local.raw(), &ei, &argErr);
        if (ei.bstrSource) SysFreeString(ei.bstrSource);
        if (ei.bstrDescription) SysFreeString(ei.bstrDescription);
        if (ei.bstrHelpFile) SysFreeString(ei.bstrHelpFile);
        return SUCCEEDED(hr);
    }

private:
    Ref<IDispatch> d_;
};

}  // namespace com
