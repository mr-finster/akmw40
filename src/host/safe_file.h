#pragma once
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace safe_file {
inline FILE* open(const std::string& path) { return fopen((path + ".tmp").c_str(), "wb"); }

inline bool done(FILE* f, const std::string& path) {
    const std::string tmp = path + ".tmp";
    bool ok = fflush(f) == 0 && ferror(f) == 0;
    ok = fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(std::filesystem::path(tmp), std::filesystem::path(path), ec);
    if (!ok || ec) {
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

}
