#include "data/rosbag/Sqlite.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

namespace spirula::rosbag {

namespace {

uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// SQLite's varint: big-endian 7-bit groups, the ninth byte whole. 0 = no room.
size_t varint(const uint8_t* p, size_t n, uint64_t& v) {
    v = 0;
    for (size_t i = 0; i < 9 && i < n; i++) {
        if (i == 8) {
            v = (v << 8) | p[i];
            return 9;
        }
        v = (v << 7) | (p[i] & 0x7F);
        if (!(p[i] & 0x80)) return i + 1;
    }
    return 0;
}

uint64_t serial_size(uint64_t t) {
    static const uint8_t fixed[12] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0, 0, 0};
    if (t < 12) return fixed[t];
    return (t - 12 - (t & 1)) / 2;
}

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string unquote(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
    if (s.size() >= 2 && (s[0] == '"' || s[0] == '`' || s[0] == '[' || s[0] == '\'')) {
        const char close = s[0] == '[' ? ']' : s[0];
        const size_t e = s.find(close, 1);
        return s.substr(1, e == std::string::npos ? std::string::npos : e - 1);
    }
    size_t e = 0;
    while (e < s.size() && !std::isspace((unsigned char)s[e]) && s[e] != '(') e++;
    return s.substr(0, e);
}

// Column names in CREATE TABLE order, and which one aliases the rowid.
void parse_columns(const std::string& sql, std::vector<std::string>& cols, int& rowid) {
    cols.clear();
    rowid = -1;
    const size_t open = sql.find('(');
    if (open == std::string::npos) return;
    int depth = 0;
    std::string part;
    std::vector<std::string> parts;
    for (size_t i = open + 1; i < sql.size(); i++) {
        const char c = sql[i];
        if (c == '(') depth++;
        if (c == ')' && depth-- == 0) {
            parts.push_back(part);
            break;
        }
        if (c == ',' && depth == 0) {
            parts.push_back(part);
            part.clear();
            continue;
        }
        part += c;
    }
    for (const std::string& p : parts) {
        const std::string l = lower(p);
        const std::string first = lower(unquote(p));
        if (first == "constraint" || first == "primary" || first == "unique" || first == "check" ||
            first == "foreign")
            continue;
        cols.push_back(unquote(p));
        if (l.find(" integer") != std::string::npos && l.find("primary key") != std::string::npos)
            rowid = (int)cols.size() - 1;
    }
}

}  // namespace

int SqliteFile::Table::column(const std::string& n) const {
    for (size_t i = 0; i < columns.size(); i++)
        if (lower(columns[i]) == lower(n)) return (int)i;
    return -1;
}

const uint8_t* SqliteFile::page(uint32_t n) const {
    if (n == 0 || n > pages_) return nullptr;
    auto it = wal_pages_.find(n);
    if (it != wal_pages_.end()) return it->second;
    const uint64_t at = (uint64_t)(n - 1) * page_size_;
    if (at + page_size_ > file_.size()) return nullptr;
    return file_.data() + at;
}

bool SqliteFile::open(const std::string& path, std::string& error) {
    const std::string e = file_.open(path);
    if (!e.empty()) {
        error = e;
        return false;
    }
    const uint8_t* h = file_.data();
    if (file_.size() < 100 || std::memcmp(h, "SQLite format 3", 16) != 0) {
        error = path + " is not an SQLite 3 database";
        return false;
    }
    page_size_ = be16(h + 16) == 1 ? 65536u : be16(h + 16);
    if (page_size_ < 512 || (page_size_ & (page_size_ - 1))) {
        error = path + ": bad page size";
        return false;
    }
    usable_ = page_size_ - h[20];
    pages_ = be32(h + 92) == be32(h + 24) && be32(h + 28) ? be32(h + 28)
                                                          : (uint32_t)(file_.size() / page_size_);

    // Committed frames of the write-ahead log, the last copy of a page winning.
    std::error_code ec;
    const std::string wal = path + "-wal";
    if (std::filesystem::file_size(wal, ec) >= 32 && !ec && wal_.open(wal).empty()) {
        const uint8_t* w = wal_.data();
        const uint32_t magic = be32(w);
        const bool big = magic == 0x377F0683u;
        if ((magic == 0x377F0682u || big) && be32(w + 8) == page_size_) {
            auto word = [&](const uint8_t* p) {
                return big ? be32(p) : (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
                                           (uint32_t)p[3] << 24;
            };
            uint32_t s0 = 0, s1 = 0;
            auto sum = [&](const uint8_t* p, size_t n) {
                for (size_t i = 0; i + 8 <= n; i += 8) {
                    s0 += word(p + i) + s1;
                    s1 += word(p + i + 4) + s0;
                }
            };
            sum(w, 24);
            if (s0 == be32(w + 24) && s1 == be32(w + 28)) {
                std::map<uint32_t, const uint8_t*> pending;
                for (uint64_t at = 32; at + 24 + page_size_ <= wal_.size(); at += 24 + page_size_) {
                    const uint8_t* f = w + at;
                    if (be32(f + 8) != be32(w + 16) || be32(f + 12) != be32(w + 20)) break;
                    sum(f, 8);
                    sum(f + 24, page_size_);
                    if (s0 != be32(f + 16) || s1 != be32(f + 20)) break;
                    pending[be32(f)] = f + 24;
                    if (be32(f + 4)) {   // a commit: everything so far is the database
                        for (auto& kv : pending) wal_pages_[kv.first] = kv.second;
                        pending.clear();
                        pages_ = be32(f + 4);
                    }
                }
            }
        }
    }

    tables_.clear();
    Table master;
    master.name = "sqlite_master";
    master.root = 1;
    master.columns = {"type", "name", "tbl_name", "rootpage", "sql"};
    bool ok = scan(master, [&](const Row& r) {
        if (r.columns() < 5 || r.text(0) != "table") return true;
        Table t;
        t.name = r.text(1);
        t.root = (uint32_t)r.integer(3);
        t.sql = r.text(4);
        parse_columns(t.sql, t.columns, t.rowid_column);
        tables_.push_back(std::move(t));
        return true;
    }, error);
    if (!ok) error = path + ": " + error;
    return ok;
}

const SqliteFile::Table* SqliteFile::table(const std::string& name) const {
    for (const Table& t : tables_)
        if (lower(t.name) == lower(name)) return &t;
    return nullptr;
}

bool SqliteFile::row_at(const uint8_t* pg, size_t cell, Row& r, std::string& error) const {
    const uint8_t* end = pg + page_size_;
    const uint8_t* p = pg + cell;
    if (p >= end) {
        error = "cell outside its page";
        return false;
    }
    uint64_t payload = 0, rowid = 0;
    size_t k = varint(p, (size_t)(end - p), payload);
    if (!k) return false;
    p += k;
    k = varint(p, (size_t)(end - p), rowid);
    if (!k) return false;
    p += k;
    const uint64_t x = usable_ - 35;
    uint64_t local = payload;
    if (payload > x) {
        const uint64_t m = ((uint64_t)(usable_ - 12) * 32 / 255) - 23;
        const uint64_t kk = m + ((payload - m) % (usable_ - 4));
        local = kk <= x ? kk : m;
    }
    if (p + local + (local < payload ? 4 : 0) > end) {
        error = "cell runs past its page";
        return false;
    }
    r.db_ = this;
    r.rowid = (int64_t)rowid;
    r.local_ = p;
    r.local_size_ = local;
    r.payload_ = payload;
    r.overflow_ = local < payload ? be32(p + local) : 0;
    // The record header: its size, then one serial type a column.
    uint8_t head[1024];
    const uint64_t hn = std::min<uint64_t>(sizeof head, payload);
    if (!r.read(0, hn, head)) {
        error = "record header unreadable";
        return false;
    }
    uint64_t hsize = 0;
    size_t at = varint(head, (size_t)hn, hsize);
    if (!at || hsize > hn) {
        error = "record header too large";
        return false;
    }
    r.types_.clear();
    r.offsets_.clear();
    uint64_t off = hsize;
    while (at < hsize) {
        uint64_t t = 0;
        const size_t n = varint(head + at, (size_t)(hsize - at), t);
        if (!n) break;
        at += n;
        r.types_.push_back(t);
        r.offsets_.push_back(off);
        off += serial_size(t);
    }
    return true;
}

bool SqliteFile::walk(uint32_t pgno, int depth, const std::function<bool(const Row&)>& fn,
                      std::string& error, const std::atomic<bool>* cancel, bool& stop) const {
    if (depth > 40) {
        error = "b-tree too deep";
        return false;
    }
    if (cancel && cancel->load()) {
        error = "cancelled";
        return false;
    }
    const uint8_t* pg = page(pgno);
    if (!pg) {
        error = "page " + std::to_string(pgno) + " is missing";
        return false;
    }
    const uint8_t* h = pg + (pgno == 1 ? 100 : 0);
    const uint8_t type = h[0];
    const uint16_t cells = be16(h + 3);
    if (type == 0x0D) {
        Row r;
        for (uint16_t i = 0; i < cells && !stop; i++) {
            if (!row_at(pg, be16(h + 8 + 2 * i), r, error)) return false;
            r.rowid_column_ = -1;
            if (!fn(r)) stop = true;
        }
        return true;
    }
    if (type != 0x05) {
        error = "page " + std::to_string(pgno) + " is not a table b-tree page";
        return false;
    }
    for (uint16_t i = 0; i < cells && !stop; i++) {
        const uint8_t* c = pg + be16(h + 12 + 2 * i);
        if (!walk(be32(c), depth + 1, fn, error, cancel, stop)) return false;
    }
    return stop || walk(be32(h + 8), depth + 1, fn, error, cancel, stop);
}

bool SqliteFile::scan(const Table& t, const std::function<bool(const Row&)>& fn, std::string& error,
                      const std::atomic<bool>* cancel) const {
    bool stop = false;
    const int alias = t.rowid_column;
    return walk(t.root, 0,
                [&](const Row& r) {
                    const_cast<Row&>(r).rowid_column_ = alias;
                    return fn(r);
                },
                error, cancel, stop);
}

bool SqliteFile::find(const Table& t, int64_t rowid, const std::function<void(const Row&)>& fn,
                      std::string& error) const {
    uint32_t pgno = t.root;
    for (int depth = 0; depth < 40; depth++) {
        const uint8_t* pg = page(pgno);
        if (!pg) {
            error = "page " + std::to_string(pgno) + " is missing";
            return false;
        }
        const uint8_t* h = pg + (pgno == 1 ? 100 : 0);
        const uint16_t cells = be16(h + 3);
        if (h[0] == 0x0D) {
            Row r;
            for (uint16_t i = 0; i < cells; i++) {
                if (!row_at(pg, be16(h + 8 + 2 * i), r, error)) return false;
                if (r.rowid != rowid) continue;
                r.rowid_column_ = t.rowid_column;
                fn(r);
                return true;
            }
            return false;
        }
        if (h[0] != 0x05) {
            error = "not a table b-tree page";
            return false;
        }
        uint32_t next = be32(h + 8);
        for (uint16_t i = 0; i < cells; i++) {
            const uint8_t* c = pg + be16(h + 12 + 2 * i);
            uint64_t key = 0;
            if (!varint(c + 4, (size_t)(pg + page_size_ - c - 4), key)) return false;
            if (rowid <= (int64_t)key) {
                next = be32(c);
                break;
            }
        }
        pgno = next;
    }
    error = "b-tree too deep";
    return false;
}

// ---- Row ----

bool SqliteFile::Row::read(uint64_t off, uint64_t n, uint8_t* dst) const {
    if (off + n > payload_) return false;
    if (off < local_size_) {
        const uint64_t k = std::min(n, local_size_ - off);
        std::memcpy(dst, local_ + off, (size_t)k);
        dst += k;
        off += k;
        n -= k;
    }
    if (n == 0) return true;
    const uint64_t per = db_->usable_ - 4;
    uint64_t pos = local_size_;
    uint32_t pg = overflow_;
    for (uint32_t hops = 0; n > 0; hops++) {
        const uint8_t* p = db_->page(pg);
        if (!p || hops > db_->pages_) return false;
        const uint64_t lo = pos, hi = pos + per;
        if (off < hi) {
            const uint64_t k = std::min(n, hi - off);
            std::memcpy(dst, p + 4 + (off - lo), (size_t)k);
            dst += k;
            off += k;
            n -= k;
        }
        pos = hi;
        pg = be32(p);
    }
    return true;
}

SqliteFile::Type SqliteFile::Row::type(int c) const {
    if (c == rowid_column_) return Type::Int;
    if (c < 0 || c >= columns()) return Type::Null;
    const uint64_t t = types_[(size_t)c];
    if (t == 0) return Type::Null;
    if (t == 7) return Type::Real;
    if (t <= 9) return Type::Int;
    if (t >= 12) return (t & 1) ? Type::Text : Type::Blob;
    return Type::Null;
}

int64_t SqliteFile::Row::integer(int c) const {
    if (c == rowid_column_ && (c >= columns() || types_[(size_t)c] == 0)) return rowid;
    if (c < 0 || c >= columns()) return 0;
    const uint64_t t = types_[(size_t)c];
    if (t == 8) return 0;
    if (t == 9) return 1;
    if (t == 7) return (int64_t)real(c);
    const uint64_t n = serial_size(t);
    if (t == 0 || t > 6 || n == 0) return 0;
    uint8_t b[8];
    if (!read(offsets_[(size_t)c], n, b)) return 0;
    int64_t v = (b[0] & 0x80) ? -1 : 0;
    for (uint64_t i = 0; i < n; i++) v = (int64_t)((uint64_t)v << 8 | b[i]);
    return v;
}

double SqliteFile::Row::real(int c) const {
    if (c < 0 || c >= columns()) return 0;
    const uint64_t t = types_[(size_t)c];
    if (t != 7) return (double)integer(c);
    uint8_t b[8];
    if (!read(offsets_[(size_t)c], 8, b)) return 0;
    uint64_t u = 0;
    for (int i = 0; i < 8; i++) u = u << 8 | b[i];
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

uint64_t SqliteFile::Row::size(int c) const {
    if (c < 0 || c >= columns() || types_[(size_t)c] < 12) return 0;
    return serial_size(types_[(size_t)c]);
}

bool SqliteFile::Row::bytes(int c, std::vector<uint8_t>& out) const {
    out.resize((size_t)size(c));
    return out.empty() || read(offsets_[(size_t)c], out.size(), out.data());
}

std::string SqliteFile::Row::text(int c) const {
    std::vector<uint8_t> b;
    if (!bytes(c, b)) return {};
    return std::string(b.begin(), b.end());
}

}  // namespace spirula::rosbag
