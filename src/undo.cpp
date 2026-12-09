#include "undo.h"
#include "common.h"
#include <cstring>
#include <vector>
#include <unordered_map>

namespace Undo {
namespace {
struct Entry {
    uintptr_t addr;
    int size;
    uint8_t orig[16];
    uint8_t cur[16];   // filled by Suspend
    uint64_t owners;   // bit per owner
};
std::vector<Entry> g_entries;
std::unordered_map<uintptr_t, size_t> g_index;   // addr -> entry

constexpr DWORD WriteFlags = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

bool Committed(uintptr_t addr, int size) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    return addr + size <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

// Some game values live in read-only sections (gravity is a constant in .rdata): unprotect for the copy.
void Put(uintptr_t addr, const void* src, int size) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT) return;
    void* p = reinterpret_cast<void*>(addr);
    if (mbi.Protect & WriteFlags) { memcpy(p, src, size_t(size)); return; }
    DWORD old;
    const DWORD rw = (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ)) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
    if (!VirtualProtect(p, size_t(size), rw, &old)) return;
    memcpy(p, src, size_t(size));
    VirtualProtect(p, size_t(size), old, &old);
}
}  // namespace

void Write(int owner, uintptr_t addr, const void* src, int size) {
    if (size <= 0 || size > 16 || owner < 0 || owner >= MaxOwners) return;
    if (!Committed(addr, size)) { Log("undo: %08X not writable, skipped", unsigned(addr)); return; }
    const uint64_t bit = 1ull << owner;
    const auto found = g_index.find(addr);
    if (found != g_index.end()) {
        Entry& e = g_entries[found->second];
        if (e.size < size) {   // same address written wider: keep the narrow original, widen with current bytes
            uint8_t cur[16];
            memcpy(cur, reinterpret_cast<void*>(addr), size_t(size));
            memcpy(cur, e.orig, size_t(e.size));
            memcpy(e.orig, cur, size_t(size));
            e.size = size;
        }
        e.owners |= bit;
        Put(addr, src, size);
        return;
    }
    Entry e{};
    e.addr = addr;
    e.size = size;
    memcpy(e.orig, reinterpret_cast<void*>(addr), size_t(size));
    e.owners = bit;
    g_index[addr] = g_entries.size();
    g_entries.push_back(e);
    Put(addr, src, size);
}

void Release(int owner) {
    if (owner < 0 || owner >= MaxOwners) return;
    const uint64_t bit = 1ull << owner;
    for (size_t i = 0; i < g_entries.size();) {
        Entry& e = g_entries[i];
        if (e.owners & bit) {
            e.owners &= ~bit;
            if (!e.owners) {
                Put(e.addr, e.orig, e.size);
                g_index.erase(e.addr);
                if (i + 1 != g_entries.size()) { g_entries[i] = g_entries.back(); g_index[g_entries[i].addr] = i; }
                g_entries.pop_back();
                continue;
            }
        }
        ++i;
    }
}

void ReleaseAddr(int owner, uintptr_t addr) {
    const auto found = g_index.find(addr);
    if (found == g_index.end() || owner < 0 || owner >= MaxOwners) return;
    const size_t i = found->second;
    Entry& e = g_entries[i];
    e.owners &= ~(1ull << owner);
    if (e.owners) return;
    Put(e.addr, e.orig, e.size);
    g_index.erase(found);
    if (i + 1 != g_entries.size()) { g_entries[i] = g_entries.back(); g_index[g_entries[i].addr] = i; }
    g_entries.pop_back();
}

void Forget(uintptr_t addr) {
    const auto found = g_index.find(addr);
    if (found == g_index.end()) return;
    const size_t i = found->second;
    g_index.erase(found);
    if (i + 1 != g_entries.size()) { g_entries[i] = g_entries.back(); g_index[g_entries[i].addr] = i; }
    g_entries.pop_back();
}

void RestoreAll() {
    // Newest first: an address written twice under different sizes still ends on its first original.
    for (size_t i = g_entries.size(); i-- > 0;) Put(g_entries[i].addr, g_entries[i].orig, g_entries[i].size);
    g_entries.clear();
    g_index.clear();
}

int Count() { return int(g_entries.size()); }

bool Original(uintptr_t addr, void* out, int size) {
    const auto found = g_index.find(addr);
    if (found == g_index.end() || g_entries[found->second].size < size) return false;
    memcpy(out, g_entries[found->second].orig, size_t(size));
    return true;
}

void Suspend() {
    for (size_t i = g_entries.size(); i-- > 0;) {
        Entry& e = g_entries[i];
        memcpy(e.cur, reinterpret_cast<void*>(e.addr), size_t(e.size));
        Put(e.addr, e.orig, e.size);
    }
}

void Resume() {
    for (Entry& e : g_entries) Put(e.addr, e.cur, e.size);
}
}  // namespace Undo
