// store.cpp
#include "store.h"

#include "util.h"

#include <algorithm>
#include <string>

namespace {

long long NowUnix() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui;
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    // 100ns intervals since 1601-01-01 -> seconds since 1970-01-01
    return static_cast<long long>((ui.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

void JsonEscape(std::string& out, const std::wstring& s) {
    std::string u = WideToUtf8(s);
    for (unsigned char c : u) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    wsprintfA(buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
}

void AppendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Minimal JSON reader tailored to our own file format. Tolerates unknown fields.
class JsonReader {
public:
    explicit JsonReader(const std::string& s) : s_(s) {
        // Skip UTF-8 BOM if present.
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            i_ = 3;
        }
    }

    bool ParseDocuments(std::vector<DocRecord>& out) {
        if (!Expect('{')) return false;
        if (Peek('}')) return true;
        for (;;) {
            std::string key;
            if (!ParseStringUtf8(key)) return false;
            if (!Expect(':')) return false;
            if (key == "documents") {
                if (!Expect('[')) return false;
                if (!Peek(']')) {
                    for (;;) {
                        DocRecord rec;
                        if (!ParseDoc(rec)) return false;
                        if (!rec.path.empty() && rec.page >= 1) out.push_back(rec);
                        if (Peek(',')) {
                            ++i_;
                            continue;
                        }
                        break;
                    }
                }
                if (!Expect(']')) return false;
            } else {
                if (!SkipValue(0)) return false;
            }
            if (Peek(',')) {
                ++i_;
                continue;
            }
            break;
        }
        return Expect('}');
    }

private:
    void Ws() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++i_;
            } else {
                break;
            }
        }
    }
    bool Peek(char c) {
        Ws();
        return i_ < s_.size() && s_[i_] == c;
    }
    bool Expect(char c) {
        Ws();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    bool ParseHex4(unsigned& v) {
        if (i_ + 4 > s_.size()) return false;
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9')
                v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f')
                v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                v |= static_cast<unsigned>(c - 'A' + 10);
            else
                return false;
        }
        return true;
    }
    bool ParseStringUtf8(std::string& out) {
        Ws();
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (i_ >= s_.size()) return false;
            char e = s_[i_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned u1 = 0;
                    if (!ParseHex4(u1)) return false;
                    unsigned cp = u1;
                    if (u1 >= 0xD800 && u1 <= 0xDBFF && i_ + 1 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                        size_t save = i_;
                        i_ += 2;
                        unsigned u2 = 0;
                        if (ParseHex4(u2) && u2 >= 0xDC00 && u2 <= 0xDFFF) {
                            cp = 0x10000 + ((u1 - 0xD800) << 10) + (u2 - 0xDC00);
                        } else {
                            i_ = save;
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    out.push_back(e);
                    break;
            }
        }
        return false;
    }
    bool ParseInt(long long& out) {
        Ws();
        bool neg = false;
        if (i_ < s_.size() && s_[i_] == '-') {
            neg = true;
            ++i_;
        }
        if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') return false;
        long long v = 0;
        while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
            v = v * 10 + (s_[i_++] - '0');
            if (v > 9007199254740991LL) return false;
        }
        // Ignore fractional/exponent part if some other tool wrote one.
        if (i_ < s_.size() && (s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E')) {
            while (i_ < s_.size() && (s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E' || s_[i_] == '+' || s_[i_] == '-' ||
                                      (s_[i_] >= '0' && s_[i_] <= '9')))
                ++i_;
        }
        out = neg ? -v : v;
        return true;
    }
    bool SkipValue(int depth) {
        if (depth > 16) return false;
        Ws();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '"') {
            std::string tmp;
            return ParseStringUtf8(tmp);
        }
        if (c == '{') {
            ++i_;
            if (Peek('}')) {
                ++i_;
                return true;
            }
            for (;;) {
                std::string k;
                if (!ParseStringUtf8(k)) return false;
                if (!Expect(':')) return false;
                if (!SkipValue(depth + 1)) return false;
                if (Peek(',')) {
                    ++i_;
                    continue;
                }
                break;
            }
            return Expect('}');
        }
        if (c == '[') {
            ++i_;
            if (Peek(']')) {
                ++i_;
                return true;
            }
            for (;;) {
                if (!SkipValue(depth + 1)) return false;
                if (Peek(',')) {
                    ++i_;
                    continue;
                }
                break;
            }
            return Expect(']');
        }
        // number / true / false / null
        size_t start = i_;
        while (i_ < s_.size()) {
            char ch = s_[i_];
            if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '.' || ch == '+' || ch == '-')
                ++i_;
            else
                break;
        }
        return i_ > start;
    }
    bool ParseDoc(DocRecord& rec) {
        if (!Expect('{')) return false;
        if (Peek('}')) return true;
        for (;;) {
            std::string key;
            if (!ParseStringUtf8(key)) return false;
            if (!Expect(':')) return false;
            if (key == "path") {
                std::string u;
                if (!ParseStringUtf8(u)) return false;
                rec.path = Utf8ToWide(u);
            } else if (key == "page") {
                long long v = 0;
                if (!ParseInt(v)) return false;
                rec.page = static_cast<int>(v);
            } else if (key == "total") {
                long long v = 0;
                if (!ParseInt(v)) return false;
                rec.total = static_cast<int>(v < 0 ? 0 : v);
            } else if (key == "updated") {
                long long v = 0;
                if (!ParseInt(v)) return false;
                rec.updated = v;
            } else {
                if (!SkipValue(1)) return false;
            }
            if (Peek(',')) {
                ++i_;
                continue;
            }
            break;
        }
        return Expect('}');
    }

    const std::string& s_;
    size_t i_ = 0;
};

}  // namespace

ResumeStore::ResumeStore(std::wstring filePath) : filePath_(std::move(filePath)) {}

const DocRecord* ResumeStore::Find(const std::wstring& path) const {
    auto it = records_.find(NormalizeDocKey(path));
    return it == records_.end() ? nullptr : &it->second;
}

bool ResumeStore::Set(const std::wstring& path, int page, int total) {
    if (path.empty() || page < 1) return false;
    std::wstring key = NormalizeDocKey(path);
    auto it = records_.find(key);
    if (it == records_.end()) {
        DocRecord r;
        r.path = path;
        r.page = page;
        r.total = total > 0 ? total : 0;
        r.updated = NowUnix();
        records_.emplace(std::move(key), std::move(r));
        dirty_ = true;
        ++revision_;
        return true;
    }
    DocRecord& r = it->second;
    bool changed = false;
    if (r.page != page) {
        r.page = page;
        changed = true;
    }
    if (total > 0 && r.total != total) {
        r.total = total;
        changed = true;
    }
    if (changed) {
        r.path = path;
        r.updated = NowUnix();
        dirty_ = true;
        ++revision_;
    }
    return changed;
}

bool ResumeStore::Erase(const std::wstring& path) {
    auto it = records_.find(NormalizeDocKey(path));
    if (it == records_.end()) return false;
    records_.erase(it);
    dirty_ = true;
    ++revision_;
    return true;
}

bool ResumeStore::Touch(const std::wstring& path) {
    auto it = records_.find(NormalizeDocKey(path));
    if (it == records_.end()) return false;
    const long long now = NowUnix();
    if (it->second.updated == now) return true;
    it->second.updated = now;
    dirty_ = true;
    ++revision_;
    return true;
}

std::vector<DocRecord> ResumeStore::SortedByUpdatedDesc() const {
    std::vector<DocRecord> out;
    out.reserve(records_.size());
    for (const auto& kv : records_) out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const DocRecord& a, const DocRecord& b) {
        if (a.updated != b.updated) return a.updated > b.updated;
        return a.path < b.path;
    });
    return out;
}

void ResumeStore::Prune() {
    if (records_.size() <= maxCount_) return;
    std::vector<std::pair<long long, std::wstring>> items;
    items.reserve(records_.size());
    for (const auto& kv : records_) items.emplace_back(kv.second.updated, kv.first);
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t toRemove = records_.size() - maxCount_;
    for (size_t k = 0; k < toRemove && k < items.size(); ++k) records_.erase(items[k].second);
}

bool ResumeStore::Load() {
    records_.clear();
    HANDLE h = CreateFileW(filePath_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    std::string data(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!data.empty()) ReadFile(h, data.data(), static_cast<DWORD>(data.size()), &read, nullptr);
    CloseHandle(h);
    data.resize(read);

    std::vector<DocRecord> docs;
    JsonReader reader(data);
    if (!reader.ParseDocuments(docs)) return false;
    for (auto& rec : docs) {
        if (!HasPathShape(rec.path)) continue;  // drop junk records such as "演示文稿1"
        records_[NormalizeDocKey(rec.path)] = std::move(rec);
    }
    dirty_ = false;
    return true;
}

bool ResumeStore::Save(bool force) {
    if (!dirty_) return true;
    ULONGLONG now = GetTickCount64();
    if (!force && lastSaveTick_ != 0 && now - lastSaveTick_ < 800) return true;

    Prune();

    std::string out;
    out.reserve(records_.size() * 96 + 64);
    out += "{\n  \"app\": \"PptResume\",\n  \"version\": 1,\n  \"documents\": [\n";
    bool first = true;
    for (const auto& rec : SortedByUpdatedDesc()) {
        if (!first) out += ",\n";
        first = false;
        out += "    {\n      \"path\": \"";
        JsonEscape(out, rec.path);
        out += "\",\n      \"page\": ";
        out += std::to_string(rec.page);
        out += ",\n      \"total\": ";
        out += std::to_string(rec.total);
        out += ",\n      \"updated\": ";
        out += std::to_string(rec.updated);
        out += "\n    }";
    }
    out += "\n  ]\n}\n";

    // Atomic-ish write: temp file then replace.
    std::wstring tmp = filePath_ + L".tmp";
    auto writeFile = [&](const std::wstring& path) -> bool {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = WriteFile(h, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
        if (ok) FlushFileBuffers(h);
        CloseHandle(h);
        return ok && written == out.size();
    };

    bool ok = writeFile(tmp) && MoveFileExW(tmp.c_str(), filePath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        ok = writeFile(filePath_);
    }
    if (ok) {
        dirty_ = false;
        lastSaveTick_ = now;
    } else {
        lastSaveTick_ = now;  // avoid hammering the disk on repeated failures
    }
    return ok;
}
