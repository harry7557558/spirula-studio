// hash_ledger_test -- a file is hashed once per size and modification time,
// across ledger instances, and again when either changes.

#include "core/HashLedger.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) failures++;
}

void write(const fs::path& file, const std::string& text) {
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "spirula_hash_ledger_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    const fs::path file = root / "image.jpg", ledger = root / "ledger.txt";
    write(file, "first bytes");
    const std::string first = spirula::sha256_file(file.string());
    {
        spirula::HashLedger hashes(ledger);
        check(!first.empty() && hashes.get(file.string()) == first, "a new file is hashed");
        hashes.save();
    }
    check(fs::is_regular_file(ledger), "the ledger is written");

    // Same size, time put back: only the bytes differ, and they are not read.
    const auto stamp = fs::last_write_time(file);
    write(file, "other bytes");
    fs::last_write_time(file, stamp);
    {
        spirula::HashLedger hashes(ledger);
        check(hashes.get(file.string()) == first, "an unchanged size and time reuses the saved hash");
        fs::last_write_time(file, stamp + std::chrono::seconds(1));
        const std::string again = hashes.get(file.string());
        check(again == spirula::sha256_file(file.string()) && again != first,
              "a new modification time hashes again");
        check(hashes.get((root / "missing.jpg").string()).empty(), "a missing file has no hash");
        hashes.save();
    }
    {
        spirula::HashLedger hashes(ledger);
        check(hashes.get(file.string()) == spirula::sha256_file(file.string()),
              "the new hash replaces the old one in the ledger");
    }
    {
        spirula::HashLedger hashes(ledger);
        hashes.remember(file.string(), std::string(64, 'a'));
        check(hashes.get(file.string()) == std::string(64, 'a'),
              "a remembered hash stands for the file's current size and time");
    }
    const fs::path unicode = root / fs::u8path(u8"街景 01.jpg");
    write(unicode, "first bytes");
    {
        spirula::HashLedger hashes(ledger);
        check(hashes.get(unicode) == first, "a native Unicode path hashes the original bytes");
        hashes.save();
    }
    const auto original_time = fs::last_write_time(unicode);
    write(unicode, "other bytes");
    fs::last_write_time(unicode, original_time);
    check(spirula::HashLedger(ledger).get(unicode) == first, "Unicode cache keys survive a restart");
    check(spirula::sha256_file(root).empty(), "a directory is not an empty file");
    write(ledger, "not a ledger\n");
    {
        spirula::HashLedger hashes(ledger);
        check(hashes.get(file.string()) == spirula::sha256_file(file.string()),
              "an unreadable ledger only costs hashing");
    }
    fs::remove_all(root, ec);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
