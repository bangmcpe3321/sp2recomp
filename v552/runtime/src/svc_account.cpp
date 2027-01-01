// acc:u0 (accounts) and the storage objects am hands out (launch parameters).
// Private fast6 override adding NX_NICKNAME + OpenPak/online display_name fallback.
#include "ipc.h"
#include "online_provider.h"

#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

namespace nx {

// One local user.
constexpr uint64_t kUserLo = 0x0000000000000001ull, kUserHi = 0x4E58485553455231ull;
const char kDefaultNickname[] = "Zagreus";

// IStorage / IStorageAccessor over a byte blob (am's storage objects).
std::shared_ptr<Service> make_storage(std::vector<uint8_t> data) {
    auto blob = std::make_shared<std::vector<uint8_t>>(std::move(data));
    auto s = std::make_shared<Service>("IStorage");
    s->cmds[0] = [blob](IpcCtx& c) {  // Open -> IStorageAccessor
        auto a = std::make_shared<Service>("IStorageAccessor");
        a->cmds[0] = [blob](IpcCtx& c) { c.push<int64_t>(int64_t(blob->size())); return 0u; };  // GetSize
        a->cmds[11] = [blob](IpcCtx& c) {                                                       // Read(offset)
            int64_t off = c.arg<int64_t>(0);
            Buffer out = c.out_buf(0);
            if (off < 0 || uint64_t(off) > blob->size()) return 0x3E880u;  // out of bounds
            size_t n = std::min<size_t>(out.size, blob->size() - size_t(off));
            std::memcpy(reinterpret_cast<void*>(out.addr), blob->data() + off, n);
            return 0u;
        };
        c.push_object(a);
        return 0u;
    };
    return s;
}

std::shared_ptr<Service> preselected_user_storage() {
    std::vector<uint8_t> d(0x88, 0);
    uint32_t magic = 0xC79497CA, selected = 1;
    std::memcpy(d.data(), &magic, 4);
    std::memcpy(d.data() + 4, &selected, 4);
    std::memcpy(d.data() + 8, &kUserLo, 8);
    std::memcpy(d.data() + 16, &kUserHi, 8);
    return make_storage(std::move(d));
}

namespace {

std::string trim_copy(std::string s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= 0x20) s.erase(s.begin());
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= 0x20) s.pop_back();
    return s;
}

void resolve_nickname(char out[0x20]) {
    std::memset(out, 0, 0x20);
    std::string src;
    if (const char* env = std::getenv("NX_NICKNAME"); env && *env) {
        src = trim_copy(env);
    }
    if (src.empty()) {
        src = trim_copy(nx::online::get_nickname());
    }
    if (src.empty()) {
        src = kDefaultNickname;
    }

    // Copy up to 10 UTF-8 code points and <= 31 bytes (Switch ProfileBase limit).
    size_t dst_len = 0;
    size_t cp_count = 0;
    for (size_t i = 0; i < src.size() && cp_count < 10;) {
        unsigned char c = static_cast<unsigned char>(src[i]);
        if (c < 0x20 || c == 0x7F) {
            ++i;
            continue;
        }
        size_t seq = 1;
        if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > src.size()) break;
        if (dst_len + seq > 31) break;
        std::memcpy(out + dst_len, src.data() + i, seq);
        dst_len += seq;
        i += seq;
        ++cp_count;
    }
    if (dst_len == 0) {
        std::memcpy(out, kDefaultNickname, sizeof(kDefaultNickname));
    }

    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) {
        log("acc: profile nickname='%s'", out);
    }
}

void push_uid(IpcCtx& c) {
    c.push<uint64_t>(kUserLo);
    c.push<uint64_t>(kUserHi);
}

void write_uid_list(IpcCtx& c) {
    Buffer out = c.out_buf(0);
    if (out.addr && out.size >= 16) {
        std::memset(reinterpret_cast<void*>(out.addr), 0, out.size);
        st<uint64_t>(out.addr, kUserLo);
        st<uint64_t>(out.addr + 8, kUserHi);
    }
}

std::shared_ptr<Service> profile() {
    auto s = std::make_shared<Service>("IProfile");
    auto base = [](IpcCtx& c) {  // ProfileBase {Uid; u64 last_edit; char nickname[0x20]}
        push_uid(c);
        c.push<uint64_t>(0);
        char name[0x20] = {};
        resolve_nickname(name);
        for (char ch : name) c.push<char>(ch);
    };
    s->cmds[0] = [base](IpcCtx& c) {  // Get(out UserData buffer) -> ProfileBase
        Buffer out = c.out_buf(0);
        if (out.addr) std::memset(reinterpret_cast<void*>(out.addr), 0, out.size);
        base(c);
        return 0u;
    };
    s->cmds[1] = [base](IpcCtx& c) { base(c); return 0u; };            // GetBase
    s->cmds[10] = [](IpcCtx& c) { c.push<uint32_t>(0); return 0u; };  // GetImageSize: no picture
    s->cmds[11] = [](IpcCtx& c) { c.push<uint32_t>(0); return 0u; };  // LoadImage
    return s;
}

std::shared_ptr<Service> manager_for_application() {
    auto s = std::make_shared<Service>("IManagerForApplication");
    s->cmds[0] = [](IpcCtx& c) { c.push<uint8_t>(0); return 0u; };  // CheckAvailability
    s->cmds[1] = [](IpcCtx& c) { c.push<uint64_t>(0x1234ABCD5678EF90ull); return 0u; };  // GetAccountId
    return s;
}

void account(Service& s) {
    s.cmds[0] = [](IpcCtx& c) { c.push<int32_t>(1); return 0u; };  // GetUserCount
    s.cmds[1] = [](IpcCtx& c) {                                     // GetUserExistence(uid)
        c.push<uint8_t>(c.arg<uint64_t>(0) == kUserLo && c.arg<uint64_t>(8) == kUserHi);
        return 0u;
    };
    s.cmds[2] = [](IpcCtx& c) { write_uid_list(c); return 0u; };  // ListAllUsers
    s.cmds[3] = [](IpcCtx& c) { write_uid_list(c); return 0u; };  // ListOpenUsers
    s.cmds[4] = [](IpcCtx& c) { push_uid(c); return 0u; };        // GetLastOpenedUser
    s.cmds[5] = [](IpcCtx& c) { c.push_object(profile()); return 0u; };  // GetProfile
    s.cmds[50] = [](IpcCtx& c) { c.push<uint8_t>(1); return 0u; };  // IsUserRegistrationRequestPermitted
    s.cmds[51] = [](IpcCtx& c) { push_uid(c); return 0u; };         // TrySelectUserWithoutInteraction
    s.cmds[100] = [](IpcCtx&) { return 0u; };                       // InitializeApplicationInfo (old)
    s.cmds[101] = [](IpcCtx& c) { c.push_object(manager_for_application()); return 0u; };
    s.cmds[140] = [](IpcCtx&) { return 0u; };  // InitializeApplicationInfo
    s.cmds[141] = [](IpcCtx& c) { write_uid_list(c); return 0u; };  // ListQualifiedUsers (SDK 16)
    s.cmds[160] = [](IpcCtx&) { return 0u; };                       // InitializeApplicationInfoV2 (SDK 16)
    s.cmds[150] = [](IpcCtx& c) { c.push<uint8_t>(0); return 0u; };  // IsUserAccountSwitchLocked
}

ServiceRegistrar r_acc_u0("acc:u0", [] { auto s = std::make_shared<Service>("acc:u0"); account(*s); return s; });
ServiceRegistrar r_acc_u1("acc:u1", [] { auto s = std::make_shared<Service>("acc:u1"); account(*s); return s; });

}  // namespace

}  // namespace nx
