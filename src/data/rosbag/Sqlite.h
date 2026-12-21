#pragma once

// A read-only SQLite 3 file reader: the schema, and a table's rows in rowid
// order or by rowid, columns read lazily so a row's blob is touched only when
// asked for. Pages committed to the write-ahead log (`<file>-wal`) win over
// the main file's, as SQLite itself would read them. Enough for a rosbag2
// .db3; no SQL, no indexes, no writing.

#include "core/MappedFile.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spirula::rosbag {

class SqliteFile {
public:
    struct Table {
        std::string name, sql;
        uint32_t root = 0;
        std::vector<std::string> columns;   // from the CREATE TABLE, in order
        int rowid_column = -1;              // an INTEGER PRIMARY KEY, stored as NULL
        int column(const std::string& n) const;
    };

    enum class Type { Null, Int, Real, Text, Blob };

    // One row as stored. Values are read from the page (and its overflow
    // chain) only when asked for.
    class Row {
    public:
        int64_t rowid = 0;
        int columns() const { return (int)types_.size(); }
        Type type(int c) const;
        int64_t integer(int c) const;
        double real(int c) const;
        uint64_t size(int c) const;   // bytes of a text or blob
        bool bytes(int c, std::vector<uint8_t>& out) const;
        std::string text(int c) const;

    private:
        friend class SqliteFile;
        const SqliteFile* db_ = nullptr;
        const uint8_t* local_ = nullptr;   // the payload's on-page part
        uint64_t local_size_ = 0, payload_ = 0;
        uint32_t overflow_ = 0;
        int rowid_column_ = -1;
        std::vector<uint64_t> types_, offsets_;
        bool read(uint64_t off, uint64_t n, uint8_t* dst) const;
    };

    bool open(const std::string& path, std::string& error);
    const Table* table(const std::string& name) const;
    const std::vector<Table>& tables() const { return tables_; }

    // Rows in rowid order; `fn` false stops. False with `error` on a damaged
    // file or when `cancel` is set.
    bool scan(const Table& t, const std::function<bool(const Row&)>& fn, std::string& error,
              const std::atomic<bool>* cancel = nullptr) const;
    // One row by rowid; false when there is none.
    bool find(const Table& t, int64_t rowid, const std::function<void(const Row&)>& fn,
              std::string& error) const;

private:
    const uint8_t* page(uint32_t n) const;
    bool walk(uint32_t pgno, int depth, const std::function<bool(const Row&)>& fn, std::string& error,
              const std::atomic<bool>* cancel, bool& stop) const;
    bool row_at(const uint8_t* pg, size_t cell, Row& r, std::string& error) const;

    MappedFile file_, wal_;
    std::map<uint32_t, const uint8_t*> wal_pages_;
    uint32_t page_size_ = 0, usable_ = 0, pages_ = 0;
    std::vector<Table> tables_;
};

}  // namespace spirula::rosbag
