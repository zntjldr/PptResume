// store.h — persistent map of document path -> last viewed page (JSON on disk).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <map>
#include <string>
#include <vector>

struct DocRecord {
    std::wstring path;      // full path as reported by the presentation app
    int page = 1;           // last known page (1-based)
    int total = 0;          // slide count when last seen (0 = unknown)
    long long updated = 0;  // unix time (seconds) of last change
};

class ResumeStore {
public:
    explicit ResumeStore(std::wstring filePath);

    const std::wstring& file_path() const { return filePath_; }

    // Reads the JSON file. Missing file is not an error (returns true).
    bool Load();

    // Writes the JSON file if dirty; non-forced saves are throttled to ~1/sec.
    bool Save(bool force);

    const DocRecord* Find(const std::wstring& path) const;

    // Records page/total for a document. Returns true when something changed.
    bool Set(const std::wstring& path, int page, int total);

    bool Erase(const std::wstring& path);

    // Refreshes only the "last used" timestamp of an existing record (no-op
    // when there is no record). Keeps the records page ordered by real use.
    bool Touch(const std::wstring& path);

    size_t Count() const { return records_.size(); }
    // Bumped on every logical change so the UI can refresh itself lazily.
    unsigned long long revision() const { return revision_; }
    std::vector<DocRecord> SortedByUpdatedDesc() const;

private:
    void Prune();

    std::wstring filePath_;
    std::map<std::wstring, DocRecord> records_;  // key = NormalizeDocKey(path)
    bool dirty_ = false;
    ULONGLONG lastSaveTick_ = 0;
    size_t maxCount_ = 300;
    unsigned long long revision_ = 0;
};
