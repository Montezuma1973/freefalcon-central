#ifndef _F4RAII_H_
#define _F4RAII_H_

// Lightweight C++17 RAII wrappers for legacy C/Win32 resources (FILE*, HANDLE,
// HKEY, CRITICAL_SECTION, and custom scoped lock callbacks).
// Header-only, zero runtime overhead, compatible with Windows MSVC and Linux win32shim.

#include <cstdio>
#include <memory>
#include <windows.h>

struct F4FileDeleter
{
    void operator()(FILE* fp) const noexcept
    {
        if (fp)
            std::fclose(fp);
    }
};

using F4ScopedFile = std::unique_ptr<FILE, F4FileDeleter>;

class F4ScopedHandle
{
public:
    explicit F4ScopedHandle(HANDLE h = nullptr) noexcept : handle_(h)
    {
    }
    ~F4ScopedHandle() noexcept
    {
        reset();
    }

    F4ScopedHandle(const F4ScopedHandle&) = delete;
    F4ScopedHandle& operator=(const F4ScopedHandle&) = delete;

    F4ScopedHandle(F4ScopedHandle&& other) noexcept : handle_(other.handle_)
    {
        other.handle_ = nullptr;
    }
    F4ScopedHandle& operator=(F4ScopedHandle&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HANDLE get() const noexcept
    {
        return handle_;
    }
    explicit operator bool() const noexcept
    {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }
    HANDLE release() noexcept
    {
        HANDLE h = handle_;
        handle_ = nullptr;
        return h;
    }
    void reset(HANDLE h = nullptr) noexcept
    {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
        handle_ = h;
    }

private:
    HANDLE handle_;
};

class F4ScopedRegKey
{
public:
    explicit F4ScopedRegKey(HKEY k = nullptr) noexcept : key_(k)
    {
    }
    ~F4ScopedRegKey() noexcept
    {
        reset();
    }

    F4ScopedRegKey(const F4ScopedRegKey&) = delete;
    F4ScopedRegKey& operator=(const F4ScopedRegKey&) = delete;

    HKEY get() const noexcept
    {
        return key_;
    }
    HKEY* put() noexcept
    {
        reset();
        return &key_;
    }
    explicit operator bool() const noexcept
    {
        return key_ != nullptr;
    }
    void reset(HKEY k = nullptr) noexcept
    {
        if (key_ != nullptr)
            RegCloseKey(key_);
        key_ = k;
    }

private:
    HKEY key_;
};

class F4ScopedCriticalSection
{
public:
    explicit F4ScopedCriticalSection(CRITICAL_SECTION& cs) noexcept : cs_(cs)
    {
        EnterCriticalSection(&cs_);
    }
    ~F4ScopedCriticalSection() noexcept
    {
        LeaveCriticalSection(&cs_);
    }

    F4ScopedCriticalSection(const F4ScopedCriticalSection&) = delete;
    F4ScopedCriticalSection& operator=(const F4ScopedCriticalSection&) = delete;

private:
    CRITICAL_SECTION& cs_;
};

// Generic RAII scope guard for paired acquire/release functions (e.g., CampEnterCriticalSection).
template <typename ReleaseFn>
class F4ScopeExit
{
public:
    explicit F4ScopeExit(ReleaseFn fn) noexcept : fn_(fn), active_(true)
    {
    }
    ~F4ScopeExit() noexcept
    {
        if (active_)
            fn_();
    }
    void dismiss() noexcept
    {
        active_ = false;
    }

    F4ScopeExit(const F4ScopeExit&) = delete;
    F4ScopeExit& operator=(const F4ScopeExit&) = delete;

private:
    ReleaseFn fn_;
    bool active_;
};

#endif // _F4RAII_H_
